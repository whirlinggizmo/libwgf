#!/usr/bin/env python3
"""Fly every game's playthrough in a phone's Chrome, over adb.

    tools/check_phone.py [--timeout SECONDS] [game ...]

For each game (default: every games/<name>/ with a wgf.json): its web export made with the
autopilot's runner kept (wgf export --web --keep-autopilot, into a temporary folder), served
here, its port reversed to the phone (adb reverse), and opened in the phone's Chrome through
Chrome's DevTools socket (adb forward to localabstract:chrome_devtools_remote). The page is
given its playthrough before it loads (globalThis.wgfAutopilot); the console is printed until
the autopilot's PASS or FAIL. An exception the page doesn't catch fails the game, even after a
PASS: a phone's Chrome found AudioContext's refusals CI's browser didn't.

The phone requires USB debugging, Chrome installed, and the screen unlocked (it is woken). One
device ready over adb ($ANDROID_SERIAL's when set) is used. Without one, or without adb, it
prints `check_phone: SKIPPING (<why>)` and exits 0: a phone isn't always connected. Audio
isn't heard: the page doesn't receive a tap, which Chrome requires before it plays.

Standard library only.
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import android  # noqa: E402
import browser  # noqa: E402
import examples  # noqa: E402
import server  # noqa: E402
import webhost  # noqa: E402

sys.path.insert(0, str(Path(__file__).resolve().parent / 'wgf'))
import game as wgf_game  # noqa: E402  (the wgf tool's: a game's wgf.json read)

ROOT = Path(__file__).resolve().parents[1]
GAMES = ROOT / 'games'

CHROME = 'com.android.chrome/com.google.android.apps.chrome.Main'
DEVTOOLS = 'localabstract:chrome_devtools_remote'
SETTLE = 5  # seconds the page runs past its autopilot's end, for an exception thrown as it stops


def why_not():
    """Why the phone can't be flown here, or None: an export requires Emscripten and a browser
    (its smoke run), and the flight one device over adb."""
    try:
        webhost.emcc()
        browser.find_browser()
    except RuntimeError as e:
        return str(e)
    adb = android.find_adb()
    if adb is None:
        return 'no adb: $ADB, PATH, or the Android SDK\'s platform-tools'
    if not android.device_ready(adb):
        serial = os.environ.get('ANDROID_SERIAL')
        return f'device {serial} not ready over adb' if serial else 'not one device ready over adb'
    return None


def adb(*args, check=True):
    done = subprocess.run([android.find_adb(), *args], capture_output=True, text=True, errors='replace')
    if check and done.returncode != 0:
        raise RuntimeError(f'adb {" ".join(args)}: {(done.stderr or done.stdout).strip()}')
    return done.stdout


def page(devtools_port, timeout=20):
    """A blank page in the phone's Chrome to fly in: Chrome's open about:blank, or a new one."""
    adb('shell', 'input', 'keyevent', 'KEYCODE_WAKEUP', check=False)
    adb('shell', 'am', 'start', '-n', CHROME, '-d', 'about:blank')
    base = f'http://127.0.0.1:{devtools_port}'
    deadline = time.monotonic() + timeout
    while True:
        try:
            listed = json.loads(urllib.request.urlopen(f'{base}/json/list', timeout=5).read())
            blank = [p for p in listed if p.get('type') == 'page' and p.get('url') == 'about:blank']
            if blank:
                return blank[0]
            request = urllib.request.Request(f'{base}/json/new?about:blank', method='PUT')
            return json.loads(urllib.request.urlopen(request, timeout=5).read())
        except OSError:
            if time.monotonic() > deadline:
                raise RuntimeError(f'the phone\'s Chrome didn\'t answer on {DEVTOOLS} within {timeout} s')
            time.sleep(1)


def described(event):
    """A console line or an uncaught exception, as text; None for another event."""
    if event.get('method') == 'Runtime.consoleAPICalled':
        return ' '.join(str(a.get('value', a.get('description', ''))) for a in event['params']['args'])
    if event.get('method') == 'Runtime.exceptionThrown':
        details = event['params']['exceptionDetails']
        frames = details.get('stackTrace', {}).get('callFrames', [])[:6]
        stack = ' < '.join(f'{f.get("functionName") or "?"}@{f.get("url", "").rsplit("/", 1)[-1]}:{f.get("lineNumber")}'
                           for f in frames)
        return f'[ERROR] uncaught: {details.get("exception", {}).get("description", details.get("text"))} | {stack}'
    return None


def fly(site, flown, timeout):
    """Fly `flown`, an autopilot's text, against the export in `site` in the phone's Chrome; True
    when it passes and nothing is thrown uncaught."""
    base, httpd = server.serve(site, assets=None)
    port = int(base.rsplit(':', 1)[1])
    devtools_port = browser.free_port()
    adb('reverse', f'tcp:{port}', f'tcp:{port}')
    adb('forward', f'tcp:{devtools_port}', DEVTOOLS)
    session = None
    try:
        session = browser.open_session(page(devtools_port)['webSocketDebuggerUrl'])
        ended, result, thrown = threading.Event(), [], []

        def on_event(event):
            text = described(event)
            if text is None:
                return
            print(text, flush=True)
            if text.startswith('[ERROR] uncaught:'):
                thrown.append(text)
            if 'wgf_autopilot: PASS' in text or 'wgf_autopilot: FAIL' in text:
                result.append('PASS' in text)
                ended.set()
        session.on_event(on_event)
        session.send('Runtime.enable')
        session.send('Page.enable')
        session.send('Page.addScriptToEvaluateOnNewDocument', {'source': f'globalThis.wgfAutopilot = {json.dumps(flown)};'})
        session.send('Page.navigate', {'url': f'http://localhost:{port}/index.html'})
        if not ended.wait(timeout):
            print(f'check_phone: nothing ended the run within {timeout} s', flush=True)
            return False
        time.sleep(SETTLE)
        agent = session.send('Runtime.evaluate', {'expression': 'navigator.userAgent', 'returnByValue': True})
        print(f'check_phone: on {agent.get("result", {}).get("value")}', flush=True)
        return result[0] and not thrown
    finally:
        if session is not None:
            try:
                session.send('Page.close')  # the game stops, and a tab isn't left on the phone for each run
            except (RuntimeError, OSError):
                pass
            session.close()
        httpd.shutdown()
        adb('reverse', '--remove', f'tcp:{port}', check=False)
        adb('forward', '--remove', f'tcp:{devtools_port}', check=False)


def games(names):
    """The games named, or every one: each folder in games/ with a wgf.json."""
    found = [d.name for d in sorted(GAMES.iterdir()) if (d / 'wgf.json').exists()]
    for name in names:
        if name not in found:
            raise SystemExit(f'check_phone: no game "{name}" in games/ ({", ".join(found) or "none"})')
    return names or found


def export(game_dir, out):
    """The game's web export in `out`, the autopilot's runner kept: the wgf tool's status and output."""
    done = subprocess.run([sys.executable, str(ROOT / 'wgf'), 'export', '--web', '--keep-autopilot', '--out', str(out)],
                          cwd=game_dir, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace',
                          timeout=1800)
    return done.returncode, done.stdout


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('games', nargs='*', help='the games to fly (default: every one)')
    ap.add_argument('--timeout', type=float, default=900, help='seconds each playthrough is given (default 900)')
    args = ap.parse_args()
    why = why_not()
    if why:
        print(f'check_phone: SKIPPING ({why})')
        return 0
    try:
        examples.prepare_games(['export'])  # the wgf tool builds against what is staged
    except RuntimeError as e:
        print(f'check_phone: FAIL (staging the web variants: {e})')
        return 1
    failed = []
    with tempfile.TemporaryDirectory(prefix='wgf-phone-') as temp:
        for name in games(args.games):
            print(f'== {name}', flush=True)
            game_dir = GAMES / name
            out = Path(temp) / name
            code, text = export(game_dir, out)
            if code != 0:
                print('\n'.join(text.strip().splitlines()[-30:]), flush=True)
                print(f'check_phone: {name}: FAIL (its export)', flush=True)
                failed.append(name)
                continue
            flown = wgf_game.Game(game_dir).playthrough.read_text(encoding='utf-8')
            try:
                ok = fly(out / 'web', flown, args.timeout)
            except RuntimeError as e:
                print(f'check_phone: {e}', flush=True)
                ok = False
            print(f'check_phone: {name}: {"PASS" if ok else "FAIL"}', flush=True)
            if not ok:
                failed.append(name)
    if failed:
        print(f'check_phone: FAIL ({", ".join(failed)})')
        return 1
    print('check_phone: PASS')
    return 0


if __name__ == '__main__':
    sys.exit(main())
