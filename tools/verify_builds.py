#!/usr/bin/env python3
"""Run before calling a change done: every build and check this machine can run.

    tools/verify_builds.py [--web] [--windows HOST] [--only STEP[,STEP...]] [--list]
    tools/verify_builds.py --quick [--only STEP[,STEP...]] [--list]
    tools/verify_builds.py --push [--windows HOST] [--only STEP[,STEP...]] [--list]
    tools/verify_builds.py ... --wait-quiet [SECONDS]

This machine's own presets, each configured, built, and tested (ctest, which runs the
header checks, tools/check_api.py, and tools/check_tools.py too), fastest first:
  linux-x64-debug-headless, -debug, -release, -release-headless, -debug-ubsan, -debug-asan,
                  -debug-tsan
                  on Linux (on Windows, windows-x64-msvc-debug-headless, -debug, and
                  -release, through Visual Studio's generator)
  windows-x64-mingw-debug-headless, -debug
                  on Linux, when MinGW-w64 is installed: built, and tested under Wine
                  when there is one (tools/wine.py)
  android-arm64-debug-headless, -debug, -release
                  on Linux, when the pinned NDK is installed (tools/android.py): built, and
                  the headless one's tests run on a device over adb when there is one (and
                  -debug's that require an activity, each as an APK: HTTP, WebSockets,
                  downloads, Android's through its Java VM), the
                  WebTransport test against wgf-echo here (the phone on Wi-Fi, this machine
                  on its network), Android not having a listener for the test's own server
then the checks of what is built on them (CHECKS below; each names what it requires):
  smoke           every example headless (tools/run_smoke.py)
  smoke-mingw     the same built with MinGW-w64, under Wine
  desktop         every example in a window on a virtual display (tools/check_desktop.py)
  desktop-mingw   the same built with MinGW-w64, under Wine, on the virtual display
With --web, also (requires Emscripten; the browser tests require a Chromium-based browser):
  wasm32-debug-headless, wasm32-debug, wasm32-release
                  configured, built, and tested (node, and the browser tests; the
                  headless one under node alone, as the JS applications' headless runs are)
and the web's checks:
  web             every example in a browser (tools/check_web.py)
  features        the feature test, every public call reached, under node and in a browser,
                  and under node on the binding trimmed (tools/check_features.py)
  js-binding      the JS binding generated, its types under TypeScript (reported skipped without
                  tsc), its typed layer trimmed, every JS example in a browser (check_js_binding.py)
  cli             the wgf tool, each command on a game it creates (tools/check_cli.py); its
                  steps requiring what this machine hasn't are skipped, and reported so
  games           every game: its generated files, its playthrough headless under node, its
                  web export within its budget (tools/check_games.py; its browser step, flying
                  each in a browser, by itself)
  shaders         gfx's committed shader headers current with their GLSL (tools/gen_shaders.py
                  --check; skipped where sokol-shdc can't be had)
  brdf-lut        the environments' committed BRDF table current (tools/gen_brdf_lut.py --check)
  actors          on Linux, the actor benchmark's bytes and time an actor against the
                  baseline, docs/benchmarks.json (tools/bench/measure_actors.py --check)
  frames          with --web: every game's export flown by its autopilot in a browser, its
                  frame times traced (tools/bench/measure_frames.py, on SwiftShader: kept
                  working, nothing recorded)
  stream          with --web: the racer streaming its track on a throttled network, first,
                  again from the cache, and offline (tools/check_racer_stream.py)
  sizes           with --web: every example's (C, JS) and game export's web size against the
                  baseline, docs/benchmarks.json (tools/measure_sizes.py --check)
  phone           with --web: every game's playthrough flown in a phone's Chrome over adb
                  (tools/check_phone.py); reported skipped without one device ready
With --windows HOST, also, on that Windows machine over ssh, the working tree as it is
(tools/run_remote_windows.py, nothing left there):
  windows-msvc    windows-x64-msvc-debug-headless and -debug, then every example
                  headless (tools/run_smoke.py)
  windows-mingw   windows-x64-mingw-debug-headless and -debug, natively, then the same

--quick is the quick tier, run before every commit (CONVENTIONS.md, "Verifying"): this
machine's debug-headless preset and its tests, every example headless (the smoke run), and the
release web build -- quick_steps below. A change to the bindings, the web host, or another
platform adds, by --only, the steps it touches. The rest runs when asked, and CI runs the
builds and tests on each push.

--push is the push tier, for a change likely to fail CI's checks, run before its push
(CONVENTIONS.md, "Verifying"; not before every push): the quick tier's steps, the sanitizer presets
(debug-ubsan, -asan, -tsan), the size check (sizes), and with --windows HOST the MSVC
presets there (windows-msvc) -- push_steps below; without --windows, windows-msvc is
reported as a skip. What CI's other jobs would find after the push, found before it.

--only runs the steps named (a preset's name, or a check's); --list prints the steps it
would run, and doesn't run anything. Stops at the first step that fails; a PASS names what was
skipped for want of a tool, so it can't be misread.

--wait-quiet waits, before the first step, for a quiet machine: no headless browser running
(another session's checks) and the load average under QUIET_LOAD, both for SECONDS on end
(QUIET_SECONDS by default), since the timing steps (actors, frames) fail on a loaded one.
Linux only (it reads /proc). Standard library only.
"""
import argparse
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))  # an embedded Python (Windows) doesn't add it
from variants import names, native, web  # noqa: E402
from usercache import cache_dir  # noqa: E402
from wine import find_wine, stop_server  # noqa: E402
import android  # noqa: E402
import msquic  # noqa: E402

QUIET_LOAD = 3.0      # the 1-minute load average --wait-quiet waits under
QUIET_SECONDS = 120   # for this long on end, unless --wait-quiet names another
QUIET_POLL = 15
# What the browsers tools/browser.py starts are named as processes (/proc/<pid>/comm, 15
# characters at most)
BROWSERS = ('brave', 'chrome', 'chromium', 'chromium-browse', 'msedge', 'headless_shell')


def headless_browsers():
    """The pids of the headless browsers running: a process named as a browser (its comm,
    never a match over a command line, which a shell running this would match too) that was
    started with --headless."""
    found = []
    for entry in Path('/proc').iterdir():
        if not entry.name.isdigit():
            continue
        try:
            if (entry / 'comm').read_text().strip() not in BROWSERS:
                continue
            # Chromium rewrites its processes' arguments as one string, joined by spaces
            argv = (entry / 'cmdline').read_bytes().replace(b'\0', b' ').split()
        except OSError:  # gone since, or not ours to read
            continue
        if any(arg.startswith(b'--headless') for arg in argv):
            found.append(int(entry.name))
    return found


def wait_quiet(seconds):
    """Wait until a headless browser hasn't run and the load has been under QUIET_LOAD for
    `seconds` on end, saying why while it waits."""
    if not Path('/proc/loadavg').exists():
        sys.exit('verify_builds: --wait-quiet reads /proc, which this machine doesn\'t have')
    said, start, quiet_since = None, time.monotonic(), None
    while True:
        load = float(Path('/proc/loadavg').read_text().split()[0])
        why = ('a headless browser running' if headless_browsers() else
               f'the load over {QUIET_LOAD}' if load >= QUIET_LOAD else None)
        now = time.monotonic()
        quiet_since = None if why else (quiet_since or now)
        if why and why != said:  # reported once each time the reason changes
            print(f'verify_builds: waiting for a quiet machine: {why} (load {load:.2f})', flush=True)
        said = why
        if quiet_since is not None and now - quiet_since >= seconds:
            break
        time.sleep(QUIET_POLL)
    print(f'verify_builds: quiet (load {load:.2f}, no headless browser for {seconds} s; '
          f'waited {time.monotonic() - start:.0f} s)', flush=True)


# fastest first
NATIVE = ['debug-headless', 'debug', 'release', 'release-headless', 'debug-ubsan', 'debug-asan', 'debug-tsan']
MINGW = ['windows-x64-mingw-debug-headless', 'windows-x64-mingw-debug']
ANDROID = ['android-arm64-debug-headless', 'android-arm64-debug', 'android-arm64-release']
WEB = [web(headless=True), web(), web(debug=False)]
# The checks after the presets: name -> (command, requires the web, what else it requires:
# None, or (a tool on PATH, a platform prefix such as 'linux', or 'adb device', and why it's required)).
CHECKS = {
    'smoke': (['tools/run_smoke.py'], False, None),
    'smoke-mingw': (['tools/run_smoke.py', '--variant', 'windows-x64-mingw-debug-headless'], False,
                    ('x86_64-w64-mingw32-gcc', 'no MinGW-w64')),
    'desktop': (['tools/check_desktop.py'], False, ('Xvfb', 'no Xvfb, the virtual X display')),
    'desktop-mingw': (['tools/check_desktop.py', '--variant', 'windows-x64-mingw-debug'], False,
                      ('x86_64-w64-mingw32-gcc', 'no MinGW-w64')),
    'web': (['tools/check_web.py'], True, None),
    'features': (['tools/check_features.py'], True, None),
    'js-binding': (['tools/check_js_binding.py'], True, None),
    'cli': (['tools/check_cli.py'], True, None),
    'games': (['tools/check_games.py', '--only', 'generated,playthrough,web'], True, None),
    'shaders': (['tools/gen_shaders.py', '--check'], False, None),
    'brdf-lut': (['tools/gen_brdf_lut.py', '--check'], False, None),
    'actors': (['tools/bench/measure_actors.py', '--check'], False,
               ('linux', 'the actor benchmark reads glibc\'s heap: Linux alone')),
    'sizes': (['tools/measure_sizes.py', '--check'], True, None),
    'frames': (['tools/bench/measure_frames.py', '--display', 'headless'], True, None),
    'stream': (['tools/check_racer_stream.py'], True, ('Xvfb', 'no Xvfb, the virtual X display it measures on')),
    'phone': (['tools/check_phone.py'], True, ('adb device', 'no phone: not one device ready over adb')),
}
# The quick tier (--quick), by step, run in the full tier's order. wasm32-debug-headless and wasm32-debug are built by the web checks
# that run on them (check_features, check_js_binding), as they require them.
QUICK_VARIANTS = ('debug-headless',)  # those this machine has
QUICK_CHECKS = {'smoke'}
# The push tier (--push), the quick tier's and these: what CI's other jobs would find after the
# push (its sanitizers, its size check, its MSVC jobs), found before it.
PUSH_VARIANTS = ('debug-ubsan', 'debug-asan', 'debug-tsan')
PUSH_CHECKS = {'sizes'}
PUSH_REMOTE = 'windows-msvc'


def quick_steps():
    """The quick tier's steps on this machine."""
    host = names_of_host()
    return {native(v) for v in QUICK_VARIANTS if v in host} | {web(debug=False)} | QUICK_CHECKS


REMOTE = {'windows-msvc': ['--msvc', '--then', 'tools/run_smoke.py --variant windows-x64-msvc-debug-headless'],
          'windows-mingw': ['--then', 'tools/run_smoke.py --variant windows-x64-mingw-debug-headless']}


def push_steps(windows):
    """The push tier's steps on this machine: the quick tier's, the sanitizer presets, the size
    check, and with a Windows host the MSVC presets there."""
    host = names_of_host()
    return (quick_steps() | {native(v) for v in PUSH_VARIANTS if v in host} | PUSH_CHECKS
            | ({PUSH_REMOTE} if windows else set()))


def names_of_host():
    """The variants this machine's presets have: debug-headless, debug, ..."""
    prefix = native('debug').rsplit('-debug', 1)[0] + '-'
    return {n[len(prefix):] for n in names() if n.startswith(prefix)}


def available(need):
    if need is None:
        return True
    what = need[0]
    if what == 'adb device':
        adb = android.find_adb()
        return adb is not None and android.device_ready(adb)
    return sys.platform.startswith(what) if what in ('linux', 'win32', 'darwin') else shutil.which(what) is not None


def steps(with_web, windows):
    """(name, what to run) for each step, in order; what to run is a preset's tested
    flag, or the command of a check."""
    notes = []
    if sys.platform.startswith('linux'):
        out = [(native(v), True) for v in NATIVE]
        if shutil.which('x86_64-w64-mingw32-gcc'):
            wine = find_wine() is not None
            out += [(p, wine) for p in MINGW]
            if not wine:
                notes.append('the MinGW presets\' tests (no Wine)')
        else:
            notes.append('the windows-x64-mingw presets (no MinGW-w64: x86_64-w64-mingw32-gcc)')
        if android.ndk() is not None:
            adb = android.find_adb()
            device = adb is not None and android.device_ready(adb)
            # the tests run on a device: the headless build's, and the window build's that require an activity
            out += [(p, device and p != 'android-arm64-release') for p in ANDROID]
            if not device:
                notes.append('the Android presets\' tests (no device over adb)')
        else:
            notes.append('the android-arm64 presets (no NDK: ANDROID_HOME, with cmake/android-ndk-version.txt\'s)')
    elif os.name == 'nt':
        out = [(native(v), True) for v in NATIVE if v in names_of_host()]
    else:
        out = []
        notes.append(f'every preset (libwgf doesn\'t have one for {sys.platform} yet)')
    if with_web:
        out += [(p, True) for p in WEB]
    for name, (command, needs_web, need) in CHECKS.items():
        if needs_web and not with_web:
            continue
        if available(need):
            out.append((name, command))
        else:
            notes.append(f'{name} ({need[1]})')
    if windows:
        out += [(step, REMOTE[step]) for step in REMOTE]
    return out, notes


def why_skipped(preset, tests):
    """Each skipped test's own SKIPPING line: ctest doesn't show the output of a test it skipped,
    so those few run again, verbosely (a skip exits at once)."""
    pattern = '|'.join(re.escape(t) for t in tests)  # a test's name, never a pattern
    done = subprocess.run(['ctest', '--preset', preset, '-V', '-R', f'^({pattern})$'], cwd=ROOT, capture_output=True,
                          text=True, errors='replace')
    return [line.split(': ', 1)[1] for line in done.stdout.splitlines() if 'SKIPPING' in line and ': ' in line]


def pinned_msquic():
    """On Linux, the pinned MsQuic's folder put first on LD_LIBRARY_PATH, for every step run
    after: the WebTransport tests load the MsQuic a native variant stages and an application
    ships (tools/msquic.py), not only a system one, which a machine may not have. Reported, the
    tests skipping, where it can't be had."""
    if sys.platform != 'linux':
        return
    library = msquic.fetch('linux-x64')
    if library is None:
        print('verify_builds: the pinned MsQuic can\'t be had; the WebTransport tests skip without a system one',
              flush=True)
        return
    paths = [str(library.parent)] + [p for p in os.environ.get('LD_LIBRARY_PATH', '').split(os.pathsep) if p]
    os.environ['LD_LIBRARY_PATH'] = os.pathsep.join(paths)


def echo_for_phone():
    """wgf-echo on this machine for the phone's WebTransport test, as Android doesn't have a
    listener for the test's own server: started from linux-x64-debug-headless's build on the
    test certificate, at this machine's address on the phone's Wi-Fi network, serving until its
    standard input ends. (the process, the URL the test is given), or (None, why) where there
    isn't one: the test then skips."""
    echo = ROOT / 'build' / 'linux-x64-debug-headless' / 'libwgf' / 'net' / 'wgf-echo'
    if sys.platform != 'linux' or not echo.is_file():
        return None, 'no wgf-echo (linux-x64-debug-headless\'s build)'
    adb = android.find_adb()
    shown = subprocess.run([adb, 'shell', 'ip -4 -o addr show wlan0'], capture_output=True, text=True).stdout.split()
    phone = shown[shown.index('inet') + 1].split('/')[0] if 'inet' in shown else None
    if phone is None:
        return None, 'the phone isn\'t on Wi-Fi (no wlan0 address)'
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:  # the address a reply to the phone leaves from
        probe.connect((phone, 9))
        here = probe.getsockname()[0]
    tests = ROOT / 'libwgf' / 'net' / 'tests'
    process = subprocess.Popen([str(echo), '--stdin', '--cert', str(tests / 'wgf_net_webtransport_test_cert.pem'),
                                '--key', str(tests / 'wgf_net_webtransport_test_key.pem')],
                               stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    for line in process.stdout:  # "wgf-echo: ws://127.0.0.1:<port>/ https://127.0.0.1:<port>/", or "... none"
        if line.startswith('wgf-echo: '):
            break
    else:
        line = ''
    if 'https://' not in line:
        process.stdin.close()
        process.wait(timeout=10)
        return None, 'wgf-echo doesn\'t serve WebTransport here (no MsQuic?)'
    threading.Thread(target=process.stdout.read, daemon=True).start()  # its log drained, never blocking it
    return process, f'https://{here}:{line.rsplit(":", 1)[1].strip("/" + chr(10))}/play'


def run(*cmd, skipped=None):
    """Run a command, its output shown as it comes; True when it succeeds. `skipped`, a
    list, collects the tests ctest reports it skipped (exit 77: a tool missing)."""
    print('$ ' + ' '.join(cmd), flush=True)
    if skipped is None:
        return subprocess.run(cmd, cwd=ROOT).returncode == 0
    with subprocess.Popen(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                          errors='replace') as process:
        for line in process.stdout:
            sys.stdout.write(line)
            if '(Skipped)' in line and ' - ' in line:  # ctest's list of the tests that did not run
                skipped.append(line.split(' - ', 1)[1].replace('(Skipped)', '').strip())
    sys.stdout.flush()
    return process.returncode == 0


def main():
    if sys.version_info < (3, 12):
        sys.exit(f'verify_builds: requires Python 3.12 or newer (BUILDING.md); this is {sys.version.split()[0]}')
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--web', action='store_true', help='the web presets too, and the web checks')
    ap.add_argument('--windows', metavar='HOST', help='also build and test on this Windows machine over ssh')
    ap.add_argument('--quick', action='store_true',
                    help='the quick tier: the steps run before every commit (quick_steps); not with --web or --windows')
    ap.add_argument('--push', action='store_true',
                    help='the push tier: the quick tier, the sanitizer presets, the size check, and with '
                         '--windows HOST the MSVC presets there (push_steps)')
    ap.add_argument('--only', help='comma-separated steps to run')
    ap.add_argument('--list', action='store_true', help='print the steps, and don\'t run anything')
    ap.add_argument('--wait-quiet', type=int, nargs='?', const=QUIET_SECONDS, metavar='SECONDS',
                    help=f'first wait until there isn\'t a headless browser and the load is under {QUIET_LOAD}, '
                         f'for SECONDS on end (default {QUIET_SECONDS})')
    args = ap.parse_args()
    only = set(args.only.split(',')) if args.only else None
    if args.quick:
        if args.web or args.windows or args.push:
            sys.exit('verify_builds: --quick is a tier of its own; the full tier is --web --windows HOST')
        args.web = True
    if args.push:
        if args.web:
            sys.exit('verify_builds: --push is a tier of its own; the full tier is --web --windows HOST')
        args.web = True

    web_checks = {name for name, (_, needs_web, _) in CHECKS.items() if needs_web}
    with_web = args.web or bool(only and only & (set(WEB) | web_checks))
    if only and only & set(REMOTE) and not args.windows:
        sys.exit('verify_builds: the windows-msvc and windows-mingw steps require --windows HOST')
    plan, notes = steps(with_web, args.windows)
    if args.quick:
        quick = quick_steps()
        plan = [(name, what) for name, what in plan if name in quick]
    if args.push:
        push = push_steps(args.windows)
        plan = [(name, what) for name, what in plan if name in push]
        if not args.windows:
            notes.append(f'{PUSH_REMOTE} (no --windows HOST: the MSVC presets, on a Windows machine over ssh)')
    if only:
        unknown = only - {name for name, _ in plan}
        if unknown:
            sys.exit(f'verify_builds: no step {", ".join(sorted(unknown))} on this machine (--list shows them)')
        plan = [(name, what) for name, what in plan if name in only]
    for note in notes:  # before anything runs, so a skip is never only in the last line
        print(f'verify_builds: SKIPPING {note}', flush=True)
    if args.list:
        for name, _ in plan:
            print(name)
        return
    if args.wait_quiet is not None:
        wait_quiet(args.wait_quiet)
    pinned_msquic()
    start_all = time.monotonic()
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))  # a stopped run cleans up as a failed one does
    try:
        run_plan(plan, args, notes)
    finally:
        if any('mingw' in name and name not in REMOTE for name, _ in plan) and find_wine():  # run_wine.py's prefix
            stop_server(os.environ.get('WINEPREFIX') or cache_dir('wine'))
    skipped = f'; SKIPPED: {"; ".join(notes)}' if notes else ''
    tier = 'the quick tier' if args.quick else 'the push tier' if args.push else ('steps ' + ','.join(sorted(only)) if only else
                                                ('the full tier' if args.web and args.windows else 'this machine\'s'))
    print(f'verify_builds: PASS ({tier}: {len(plan)} steps, {time.monotonic() - start_all:.0f} s{skipped})')


def run_plan(plan, args, notes):
    """Each step of the plan in turn, stopping at the first that fails."""
    for name, what in plan:
        print(f'== {name}', flush=True)
        start = time.monotonic()
        tests_skipped = []
        if name in REMOTE:
            ok = run(sys.executable, 'tools/run_remote_windows.py', args.windows, *what, skipped=tests_skipped)
            if tests_skipped:
                notes.append(f'{len(tests_skipped)} of {name}\'s tests on {args.windows} ({", ".join(tests_skipped)})')
                print(f'verify_builds: SKIPPED {notes[-1]}', flush=True)
        elif name in CHECKS:
            ok = run(sys.executable, *what)
        else:
            echo = None
            if what and name == 'android-arm64-debug-headless':  # the WebTransport test's server, which the phone can't run
                echo, url = echo_for_phone()
                if echo is None:
                    print(f'verify_builds: the WebTransport test skips on the phone: {url}', flush=True)
                else:
                    os.environ['WGF_TEST_ECHO_URL'] = url
                    print(f'verify_builds: the phone\'s WebTransport test against {url}', flush=True)
            try:
                ok = (run('cmake', '--preset', name) and run('cmake', '--build', '--preset', name)
                      and (not what or run('ctest', '--preset', name, '--output-on-failure', skipped=tests_skipped)))
            finally:
                if echo is not None:
                    os.environ.pop('WGF_TEST_ECHO_URL', None)
                    echo.stdin.close()
                    echo.wait(timeout=10)
            if tests_skipped:
                notes.append(f'{len(tests_skipped)} of {name}\'s tests ({", ".join(tests_skipped)})')
                print(f'verify_builds: SKIPPED {notes[-1]}; why, from each:', flush=True)
                for line in why_skipped(name, tests_skipped):
                    print(f'  {line}', flush=True)
        if not ok:
            sys.exit(f'verify_builds: FAIL at {name}')
        print(f'== {name}: ok ({time.monotonic() - start:.0f} s)', flush=True)


if __name__ == '__main__':
    main()
