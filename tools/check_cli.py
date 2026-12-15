#!/usr/bin/env python3
"""Check the wgf tool: each of its commands, on a game it creates from the template.

    tools/check_cli.py [--only STEP[,STEP...]] [--keep]

In a scratch directory (under this machine's headless build), `wgf new` creates a JS game,
then each command is run on it as a developer would, and judged by what it created and
what it printed:
  new         the game's files, its name in them, its language js; a second new into it
              refused
  build       --headless (the headless web host for node, its modules, its assets) and
              --web (its page, its modules, the host and the JS binding, its assets); a
              desktop build refused
  run         --frames 30, and --autopilot: runs under node that end at their frame, passing
  autopilot   the game's smoke autopilot, headless and --web: PASS; a failing one: FAIL,
              and why; one named without its folder found in the game's autopilot
              folder, and a missing one named, not a traceback;
              --web saving an autopilot's two named screenshots
  dump        the ship, as a scene file's text; flown by --autopilot to its end, turned on;
              inspect showing the ship at a frame; watch its turn changing over frames,
              --until finding the first frame past a turn, a js: key's value at each frame
              (the template's wgfInspect.frames) and a throwing one's error, and an actor
              that isn't there refused, the actors there named; the staged watch_run.py's
              autopilot flown by `wgf run`, and its summary of what that logged
  screenshot  a PNG of frame 30, from a browser, and one flown there by --autopilot
  serve       the page reached in a browser, its module edited while it runs: the page
              loads again, the new code saying so, its frame count from the start; then a
              texture, a glTF, a sound, two fonts, an image, a cubemap, a packed shader,
              and (where the staged packer has sokol-shdc) a shader's source saved changed: the page
              loads again with the new ones
  export      export/web: a trimmed host, its assets' manifests written (none in the
              game's), no link in it, flown by the autopilot --autopilot names (the smoke
              one, here, by its name alone); a desktop export refused
  langs       `wgf new --lang c`: the application's name in it, built with CMake against the
              headless variant (templates/c/, cmake/wgf_app.cmake), and run 120 frames: its
              own log line at the last, its assets beside it, no error; and a language the
              tool doesn't generate refused
  android     `wgf new --lang c` built with the staged Android toolchain against
              android-arm64-debug: its APK, with the application's library and its assets;
              where adb sees a device, installed and started there (its _start target), its
              own log line read back
A step that can't run here (no Emscripten, node, browser, cmake, or Android SDK) prints
`check_cli: SKIPPING <step> (<why>)`, and the last line repeats every skip. Standard
library only.
"""
import argparse
import json
import os
import re
import struct
import shutil
import subprocess
import sys
import threading
import time
import zipfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import android  # noqa: E402
import browser  # noqa: E402
import examples  # noqa: E402
import variants  # noqa: E402
import webhost  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
WGF = ROOT / 'wgf'
STEPS = ('new', 'build', 'run', 'autopilot', 'dump', 'screenshot', 'serve', 'export', 'langs', 'android')
NAME = 'clitest'


def wgf(game_dir, *args, timeout=900):
    """Run `wgf <args>` in `game_dir`: (exit code, its output)."""
    done = subprocess.run([sys.executable, str(WGF), *args], cwd=game_dir, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, errors='replace', timeout=timeout)
    return done.returncode, done.stdout


def problem(what, output=''):
    print(f'check_cli: {what}')
    if output:
        print('\n'.join(output.strip().splitlines()[-25:]))
    return False


def needs(headless=False, browser_too=False):
    """Why a step can't run here, or None: every step builds on Emscripten's web host; a
    headless run is under node, a page in a browser."""
    try:
        webhost.emcc()
    except RuntimeError as e:
        return str(e)
    if headless and shutil.which('node') is None:
        return 'no node on PATH'
    if browser_too:
        try:
            browser.find_browser()
        except RuntimeError as e:
            return str(e)
    return None


def step_new(base, game):
    code, out = wgf(base, 'new', str(game), '--name', NAME)
    if code != 0:
        return problem('wgf new failed', out)
    made = out
    data = json.loads((game / 'wgf.json').read_text())
    text = ''.join((game / f).read_text() for f in ('src/main.js', 'web/index.html'))
    if data.get('name') != NAME or data.get('lang') != 'js' or NAME not in text or '@NAME@' in text:
        return problem('wgf new: the name isn\'t in wgf.json, main.js, and its page, or its language isn\'t js')
    code, out = wgf(base, 'new', str(game))
    if code == 0:
        return problem('wgf new into a game\'s directory wasn\'t refused', out)
    project = game / 'wgf.json'  # a key the tool doesn't read: refused by name, before anything is built
    project.write_text(json.dumps({**data, 'web_budget': 100}))
    code, out = wgf(game, 'build', '--headless')
    project.write_text(json.dumps(data, indent='\t') + '\n')
    if code == 0 or '"web_budget" isn\'t a key of wgf.json' not in out or 'web_budget_kb' not in out:
        return problem('wgf build: a wgf.json with a key the tool doesn\'t read wasn\'t refused naming it', out)
    said = [line for line in made.splitlines() if 'serve` runs it' in line]
    if not said or not (f'{WGF} serve' in said[0] or ' wgf serve' in said[0] or f'{WGF}.cmd serve' in said[0]):
        return problem('wgf new: its message doesn\'t name a wgf that runs from the game', made)
    shells = ''
    if os.name == 'nt':  # Windows' launcher, as a developer types it: usage through, an exit code back
        cmd = str(WGF) + '.cmd'
        for shell in ('cmd', 'PowerShell'):
            for args, wanted in ((['--help'], 0), (['no-such-command'], 2)):
                run_it = (['cmd', '/c', cmd, *args] if shell == 'cmd' else  # PowerShell: the call in its own text
                          ['powershell', '-NoProfile', '-Command', f"& '{cmd}' {' '.join(args)}; exit $LASTEXITCODE"])
                done = subprocess.run(run_it, cwd=game, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                      text=True, errors='replace', timeout=120)
                if done.returncode != wanted or (wanted == 0 and 'usage: wgf' not in done.stdout):
                    return problem(f'wgf.cmd in {shell}: {" ".join(args)} exited {done.returncode}, not {wanted}',
                                   done.stdout)
        shells = '; wgf.cmd from cmd and PowerShell, its exit codes preserved'
    print(f'check_cli: new: created, named, in JS, its message naming the wgf to run; a second new into it '
          f'refused; and a wgf.json with a key the tool doesn\'t read refused by name{shells}')
    return True


def step_build(game):
    """Headless (for node) and for the web, against what is staged, the staged hosts left as they
    were; a desktop build refused."""
    why = needs()
    if why:
        return why
    hosts = [variants.lib(v) / 'wgf-host.wasm' for v in (variants.web(headless=True), variants.web())]
    before = [h.stat().st_mtime_ns for h in hosts]
    main = game / 'src' / 'main.js'  # an option it is run with, logged, for --query's checks
    main.write_text(main.read_text(encoding='utf-8').replace(
        'attach(host);\n', 'attach(host);\nconsole.log(`check_cli query: seed=${App.getOption("seed")}`);\n', 1),
        encoding='utf-8')
    code, out = wgf(game, 'build', '--headless')
    built = game / 'build' / 'headless'
    missing = [n for n in ('wgf-host.js', 'wgf-host-headless.js', 'wgf-host.wasm', 'main.js', 'assets/CREDITS.md')
               if not (built / n).exists()]
    if code != 0 or missing:
        return problem(f'wgf build --headless: missing {missing}', out)
    code, out = wgf(game, 'build', '--web')
    site = game / 'build' / 'web'
    missing = [n for n in ('index.html', 'main.js', 'wgf-host.js', 'wgf-host.wasm', 'wgf.js', 'wgf-typed.js',
                           'assets/CREDITS.md') if not (site / n).exists()]
    if code != 0 or missing:
        return problem(f'wgf build --web: missing {missing}', out)
    if [h.stat().st_mtime_ns for h in hosts] != before:
        return problem('wgf build: the staged web hosts were written again; the tool builds against what is staged')
    code, out = wgf(game, 'build', '--desktop')
    if code == 0:
        return problem('wgf build --desktop: a JS game\'s desktop build wasn\'t refused', out)
    print('check_cli: build: headless (for node) and for the web, each with its modules and assets beside it, '
          'the staged hosts left as they were; a desktop build refused')
    return True


def step_run(game):
    why = needs(headless=True)
    if why:
        return why
    code, out = wgf(game, 'run', '--frames', '30', '--no-build')
    if code != 0 or 'wgf_autopilot: PASS (0 of 0 expectations failed, 30 frames)' not in out:
        return problem('wgf run --frames 30: not a passing 30-frame run', out)
    fly = game / 'autopilot' / 'fly.autopilot'
    fly.write_text('wgf-autopilot 1\nat 40 expect frames >= 40\nat 90 end\n')
    code, out = wgf(game, 'run', '--autopilot', 'autopilot/fly.autopilot', '--no-build')
    if code != 0 or 'wgf_autopilot: PASS (0 of 1 expectations failed, 91 frames)' not in out:
        return problem('wgf run --autopilot: not the file\'s passing 91-frame run', out)
    code, out = wgf(game, 'run', '--frames', '5', '--query', 'seed=7&enemies=200', '--no-build')
    if code != 0 or 'check_cli query: seed=7' not in out:
        return problem('wgf run --query: the application didn\'t read seed=7 from the query it was run with', out)
    print('check_cli: run: 30 frames, and an autopilot file\'s 91, headless under node, passed; run with a query, '
          'its option read')
    return True


def step_autopilot(game):
    """The smoke autopilot headless (and a failing one), and in a browser."""
    why = needs(headless=True, browser_too=True)
    if why:
        return why
    code, out = wgf(game, 'autopilot', 'autopilot/smoke.autopilot', '--no-build')
    if code != 0 or 'autopilot autopilot/smoke.autopilot: PASS' not in out:
        return problem('wgf autopilot: the smoke autopilot didn\'t pass headless', out)
    failing = game / 'autopilot' / 'failing.autopilot'
    failing.write_text('wgf-autopilot 1\nat 10 expect frames > 1000\nat 10 end\n')
    code, out = wgf(game, 'autopilot', 'autopilot/failing.autopilot', '--no-build')
    if code == 0 or 'FAIL' not in out:
        return problem('wgf autopilot: a failing one passed', out)
    if not any(line.startswith('wgf: autopilot') and 'frames' in line and 'FAIL' not in line[-6:]
               for line in out.splitlines()):
        return problem('wgf autopilot: a failing one didn\'t state why under its FAIL', out)
    verdict = [line for line in out.splitlines() if line.startswith('wgf: autopilot')][-1]
    if ': FAIL: ' not in verdict or 'frames' not in verdict:
        return problem('wgf autopilot: a failing one\'s last line didn\'t retain its reason with its FAIL', out)
    code, out = wgf(game, 'autopilot', 'smoke.autopilot', '--no-build')
    if code != 0 or 'autopilot smoke.autopilot: PASS' not in out:
        return problem('wgf autopilot: one named without its folder wasn\'t found in the game\'s autopilot folder', out)
    code, out = wgf(game, 'autopilot', 'nowhere.autopilot', '--no-build')
    if code == 0 or 'no autopilot file nowhere.autopilot' not in out or 'Traceback' in out:
        return problem('wgf autopilot: a missing file wasn\'t named as missing', out)
    code, out = wgf(game, 'autopilot', 'autopilot/smoke.autopilot', '--web', '--query', '?seed=9', '--no-build')
    if code != 0 or 'PASS' not in out:
        return problem('wgf autopilot --web: the smoke autopilot didn\'t pass in a browser', out)
    if 'check_cli query: seed=9' not in out:
        return problem('wgf autopilot --web --query: the page didn\'t read seed=9 from the query it was run with', out)
    shots = game / 'autopilot' / 'shots.autopilot'
    shots.write_text('wgf-autopilot 1\nat 20 screenshot first\nat 40 screenshot second\nat 60 end\n')
    folder = game / 'build' / 'check-shots'
    if folder.exists():
        shutil.rmtree(folder)
    code, out = wgf(game, 'autopilot', 'autopilot/shots.autopilot', '--web', '--no-build', '--screenshots', str(folder))
    missing = [n for n in ('first.png', 'second.png') if not (folder / n).exists()]
    if code != 0 or missing:
        return problem(f'wgf autopilot --web --screenshots: {", ".join(missing) or "the run failed"}', out)
    print('check_cli: autopilot: the smoke autopilot passed headless, a failing one failed, saying why on its FAIL '
          'line; one found by its name alone, a missing one named; the smoke autopilot passed in a browser, run with a query, its two '
          'named screenshots saved')
    return True


def step_dump(game):
    why = needs(headless=True)
    if why:
        return why
    code, out = wgf(game, 'dump', '--frame', '20', '--no-build')
    if code != 0 or not out.startswith('wgf-scene 2') or 'actor "ship"' not in out or 'motion ' not in out:
        return problem('wgf dump: not the ship as a scene file', out)
    early = turned(out)
    fly = game / 'autopilot' / 'fly.autopilot'
    fly.write_text('wgf-autopilot 1\nat 40 expect frames >= 40\nat 90 end\n')
    code, out = wgf(game, 'dump', '--autopilot', 'autopilot/fly.autopilot', '--no-build')
    late = turned(out) if code == 0 else None
    if late is None or early is None or not late > early:
        return problem(f'wgf dump --autopilot: not the ship turned on to frame 90 ({early} at 20, {late} after)', out)
    code, out = wgf(game, 'inspect', 'ship', '--frame', '20', '--no-build')
    if code != 0 or 'frame 20: 1 of' not in out or 'actor "ship"' not in out or 'transform ' not in out:
        return problem('wgf inspect ship: not the ship at frame 20', out)
    code, out = wgf(game, 'watch', 'ship', 'transform.rotation.z', '--from', '10', '--frames', '40', '--every', '10',
                    '--until', f'transform.rotation.z > {early + 0.01:.6g}', '--no-build')
    if code != 0 or 'changed 3 time(s)' not in out or 'first at frame 30' not in out or 'actor "ship"' not in out:
        return problem('wgf watch ship: not its turn changing at 20, 30, and 40, first past frame 20\'s at 30', out)
    code, out = wgf(game, 'watch', '*', 'js:wgfInspect.frames', 'js:no_such_name', '--from', '10', '--frames', '3',
                    '--no-build')
    if code != 0 or 'js:wgfInspect.frames:\n  present in 3 of 3' not in out or '!no_such_name is not defined' not in out:
        return problem('wgf watch js:: not the template\'s frames at each frame, and a name that isn\'t there '
                       'as its error', out)
    # the staged watcher, as a binding uses it: its autopilot flown by a run, its log summed up
    watcher = ROOT / 'tools' / 'watch_run.py'
    done = subprocess.run([sys.executable, str(watcher), 'autopilot', '--from', '10', '--frames', '30', '--every', '10'],
                          stdout=subprocess.PIPE, text=True)
    (game / 'autopilot' / 'watched.autopilot').write_text(done.stdout, encoding='utf-8')
    code, log = wgf(game, 'run', '--autopilot', 'autopilot/watched.autopilot', '--no-build')
    (game / 'build' / 'watched.log').write_text(log, encoding='utf-8')
    done = subprocess.run([sys.executable, str(watcher), 'summary', str(game / 'build' / 'watched.log'), 'ship',
                           'transform.rotation.z', '--rows', '0'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True)
    if done.returncode != 0 or code != 0 or 'changed 2 time(s)' not in done.stdout:
        return problem('watch_run.py: not the ship\'s turn changing at 20 and 30, from its autopilot\'s run',
                       done.stdout + log)
    code, out = wgf(game, 'watch', 'nothing_here', 'transform.position.x', '--frames', '5', '--no-build')
    if code == 0 or 'no actor matches' not in out or 'ship' not in out:
        return problem('wgf watch of an actor that isn\'t there: not refused, naming the actors there', out)
    print(f'check_cli: dump: the ship, as a scene file\'s text; flown on by an autopilot, turned {early:.2f} -> {late:.2f}; '
          'inspected at a frame; its turn watched over frames, --until finding when it passed frame 20\'s; js: keys '
          'read; watch_run.py\'s autopilot run and its log summed up; an actor '
          'that isn\'t there refused')
    return True


def turned(dump):
    """The ship's turn in a dump, radians: its transform's rotation z."""
    for line in dump.splitlines():
        if 'transform ' in line and 'rotation=' in line:
            return float(line.split('rotation=')[1].split()[0].split(',')[2])
    return None


def step_screenshot(game):
    why = needs(browser_too=True)
    if why:
        return why
    shot = game / 'build' / 'shot.png'
    code, out = wgf(game, 'screenshot', '--frame', '30', '--out', str(shot), '--no-build')
    if code != 0 or not shot.exists() or shot.read_bytes()[:8] != b'\x89PNG\r\n\x1a\n':
        return problem('wgf screenshot: no PNG', out)
    small = game / 'build' / 'small.png'
    code, out = wgf(game, 'screenshot', '--frame', '10', '--size', '320x240', '--query', 'seed=3', '--out', str(small),
                    '--no-build')
    wide = int.from_bytes(small.read_bytes()[16:20], 'big') if small.exists() else 0
    if code != 0 or not (0 < wide <= 320):
        return problem(f'wgf screenshot --size 320x240: not a PNG 320 wide or less ({wide})', out)
    code, out = wgf(game, 'screenshot', '--size', '320', '--no-build')
    if code == 0 or 'WIDTHxHEIGHT' not in out:
        return problem('wgf screenshot --size 320: a size that isn\'t WIDTHxHEIGHT wasn\'t refused', out)
    flown = game / 'build' / 'flown.png'
    fly = game / 'autopilot' / 'fly.autopilot'
    fly.write_text('wgf-autopilot 1\nat 40 expect frames >= 40\nat 90 end\n')
    code, out = wgf(game, 'screenshot', '--autopilot', 'autopilot/fly.autopilot', '--out', str(flown), '--no-build')
    if code != 0 or not flown.exists() or 'frame 90 saved' not in out:
        return problem('wgf screenshot --autopilot: no PNG at the autopilot\'s end (frame 90)', out)
    broken = game / 'autopilot' / 'broken.autopilot'  # an expectation failed on the way: the run goes on
    broken.write_text('wgf-autopilot 1\nat 10 expect frames > 1000\nat 90 end\n')
    flown.unlink()
    code, out = wgf(game, 'screenshot', '--autopilot', 'autopilot/broken.autopilot', '--out', str(flown), '--no-build')
    if not flown.exists() or 'frame 90 saved' not in out:
        return problem('wgf screenshot --autopilot: a failed expectation on the way stopped the run before frame 90', out)
    own = game / 'autopilot' / 'own.autopilot'  # its own screenshot line, earlier: --frame must win
    own.write_text('wgf-autopilot 1\nat 20 screenshot early\nat 40 expect frames >= 40\nat 90 end\n')
    code, out = wgf(game, 'screenshot', '--autopilot', 'autopilot/own.autopilot', '--frame', '60', '--out',
                    str(flown), '--no-build')
    if code != 0 or 'frame 60 saved' not in out or 'left out' not in out:
        return problem('wgf screenshot --frame: the autopilot\'s own screenshot line won, or wasn\'t reported', out)
    code, out = wgf(game, 'screenshot', '--frame', '100000', '--timeout', '3', '--out', str(flown), '--no-build')
    if code == 0 or 'within 3 s' not in out or '--timeout' not in out:
        return problem('wgf screenshot --timeout: a frame past the time given wasn\'t reported to have run out of time', out)
    print(f'check_cli: screenshot: frame 30, {shot.stat().st_size} bytes of PNG; frame 10 at --size 320x240 with a '
          'query; a size that isn\'t WIDTHxHEIGHT refused; frame 90, flown there, a failed '
          'expectation on the way or not; frame 60 over the autopilot\'s own screenshot line, reported; and a frame past '
          '--timeout reported to have run out of time')
    return True


def png(size, height=None):
    """A PNG of `size` by `size` red pixels, or `size` wide and `height` high."""
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xFFFFFFFF)
    height = size if height is None else height
    rows = b''.join(b'\x00' + b'\xff\x00\x00\xff' * size for _ in range(height))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, height, 8, 6, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


def wav(milliseconds):
    """A WAV of a quiet tone, mono, 16 bits at 8 kHz, `milliseconds` long."""
    frames = 8 * milliseconds
    data = b''.join(struct.pack('<h', 2000 if (i // 8) % 2 else -2000) for i in range(frames))
    return (b'RIFF' + struct.pack('<I', 36 + len(data)) + b'WAVEfmt ' +
            struct.pack('<IHHIIHH', 16, 1, 1, 8000, 16000, 2, 16) + b'data' + struct.pack('<I', len(data)) + data)


def font_file(which):
    """One of the examples' two typefaces' bytes: 'mono', or 'komika', which is wider."""
    name = 'JetBrainsMono/JetBrainsMono-Regular.ttf' if which == 'mono' else 'Komika/KOMIKAH_.ttf'
    return (ROOT / 'examples' / 'assets' / 'fonts' / name).read_bytes()


def car_gltf(x):
    """A glTF of one triangle, its node "body" at `x`, its buffer inside it."""
    return json.dumps({
        'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': [0]}],
        'nodes': [{'name': 'body', 'mesh': 0, 'translation': [x, 0, 0]}],
        'meshes': [{'primitives': [{'attributes': {'POSITION': 0}}]}],
        'buffers': [{'uri': 'data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA',
                     'byteLength': 36}],
        'bufferViews': [{'buffer': 0, 'byteLength': 36}],
        'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': 3, 'type': 'VEC3',
                       'min': [0, 0, 0], 'max': [1, 1, 0]}]})


def packer_ready():
    """Whether libwgf's staged wgf-pack-shader has sokol-shdc beside it (tools/stage_variant.py
    copies it from the user cache): what `wgf serve` packs a shader's source with. Looked for,
    never fetched."""
    packer = variants.pack_shader()
    return packer.exists() and any((packer.parent / n).is_file() for n in ('sokol-shdc', 'sokol-shdc.exe'))


# What the serve step's game imports from the typed layer beside the template's own.
SERVE_IMPORTS = ('Cubemap', 'CubemapLayout', 'Font', 'Image', 'Material', 'Mesh', 'Model', 'Shader', 'Sound',
                 'Texture')


def served_assets(packs):
    """What the serve step's game loads, one of each kind a page handles differently (the
    browser decodes it, or the web has code of its own for it). Each: the word its value
    follows in the page's log, its file (in `dir` of the game: its assets' unless it specifies),
    the JS that declares, creates, and prints it, its file's bytes first and saved changed,
    whether a value is the first file's, or (given the first's) the changed one's, and a file
    of the assets' written with the first (`packed`, its path and bytes). With `packs`
    (sokol-shdc cached), a shader's source too, which `wgf serve` packs into the assets as it
    is saved."""
    shaders = ROOT / 'examples' / 'assets' / 'shaders'
    sources = ROOT / 'examples' / 'shaders'

    def fnt(line):
        return (f'common lineHeight={line} base=8 scaleW=8 scaleH=8 pages=1 packed=0\n'
                'page id=0 file="tiny.png"\n'
                'char id=65 x=0 y=0 width=5 height=7 xoffset=0 yoffset=1 xadvance=6 page=0 chnl=15\n').encode()

    def asset(word, file, name, make, say, first, changed, was, now, dir='assets', packed=None):
        return {'word': word, 'file': file, 'name': name, 'make': make, 'say': say, 'first': first,
                'changed': changed, 'was': was, 'now': now, 'dir': dir, 'packed': packed}

    source = [
        # a shader's source, packed by wgf serve as it is saved, then loaded again: whether it
        # has the parameter only the changed one has
        asset('packed', 'shaders/look2.glsl', 'look2',
              'look2 = Material.createCustom(Shader.create("shaders/look2.wgfshader"));',
              '(look2.setFloat("speed", 1.0) ? 1 : 0)', (sources / 'toon.glsl').read_bytes(),
              (sources / 'dissolve.glsl').read_bytes(), lambda v: v == 0, lambda v, first: v == 1,
              dir='.', packed=('shaders/look2.wgfshader', (shaders / 'toon.wgfshader').read_bytes())),
    ] if packs else []

    return source + [
        asset('rock', 'rock.png', 'rock', 'rock = Texture.create("rock.png");', 'rock.getWidth()',
              png(2), png(4), lambda v: v == 2, lambda v, first: v == 4),
        asset('body', 'car.gltf', 'car', 'App.enableGltf();\n    car = Model.create(Mesh.create("car.gltf"));',
              'Math.trunc(car.findNode("body")?.getPosition().x ?? 0)', car_gltf(1).encode(),
              car_gltf(3).encode(), lambda v: v == 1, lambda v, first: v == 3),
        # a sound's length in milliseconds
        asset('beep', 'beep.wav', 'beep', 'beep = Sound.create("beep.wav");',
              'Math.trunc(beep.getDuration() * 1000)', wav(100), wav(300),
              lambda v: 50 < v < 200, lambda v, first: v > 200),
        # a line's width in a TrueType font: another typeface's is another width
        asset('words', 'face.ttf', 'face', 'face = Font.create("face.ttf");',
              'Math.trunc(face.measure("Hello, world", 40).x)', font_file('mono'), font_file('komika'),
              lambda v: v > 0, lambda v, first: v > 0 and v != first),
        asset('pic', 'pic.png', 'pic', 'pic = Image.create("pic.png");', 'pic.getWidth()',
              png(2), png(6), lambda v: v == 2, lambda v, first: v == 6),
        # a bitmap font's line height; its page is tiny.png
        asset('line', 'tiny.fnt', 'tiny', 'App.enableBitmapFonts();\n    tiny = Font.create("tiny.fnt");',
              'Math.trunc(tiny.getSize())', fnt(10), fnt(12), lambda v: v == 10, lambda v, first: v == 12),
        # a cubemap of one image, a row of six faces: a face's size
        asset('sky', 'sky.png', 'sky', 'sky = Cubemap.create("sky.png", CubemapLayout.AUTO);',
              'sky.getSize()', png(12, 2), png(24, 4), lambda v: v == 2, lambda v, first: v == 4),
        # a custom shader: whether it has the parameter only the changed one has
        asset('speed', 'shaders/look.wgfshader', 'look',
              'look = Material.createCustom(Shader.create("shaders/look.wgfshader"));',
              '(look.setFloat("speed", 1.0) ? 1 : 0)', (shaders / 'toon.wgfshader').read_bytes(),
              (shaders / 'dissolve.wgfshader').read_bytes(), lambda v: v == 0, lambda v, first: v == 1),
    ]


def write_assets(game, assets, which):
    """Each asset's `which` bytes ('first', 'changed') saved over its file, and with the
    first, the file of the assets it comes with."""
    for a in assets:
        files = [(game / a['dir'] / a['file'], a[which])]
        if which == 'first' and a['packed'] is not None:
            files.append((game / 'assets' / a['packed'][0], a['packed'][1]))
        for path, data in files:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)


def step_serve(game):
    """The page in a browser, its application loading one asset of each kind served_assets lists
    (a texture, a glTF, a sound, a TrueType font, an image, a bitmap font, a cubemap, a
    custom shader, and, where the packer has sokol-shdc, a shader's source that the server
    packs). Under `wgf serve`: src/main.js edited while it runs, and the page loads again
    with the new code's line, its frame count from the start; then every asset saved
    changed, and it loads again with them."""
    why = needs(browser_too=True)
    if why:
        return why
    examples.prepare(variants.native('debug-headless'))  # its wgf-pack-shader, staged
    packs = packer_ready()
    assets = served_assets(packs)
    if not packs:
        print('check_cli: serve: a shader\'s source SKIPPED: no sokol-shdc beside the staged wgf-pack-shader '
              '(tools/setup_shdc.py fetches it into the cache, and staging a native variant places it there)')
    write_assets(game, assets, 'first')
    (game / 'assets' / 'tiny.png').write_bytes(png(8))  # the bitmap font's page
    main = game / 'src' / 'main.js'
    declared = ''.join(f'let {a["name"]} = null;\n' for a in assets)
    made = ''.join(f'    {a["make"]}\n' for a in assets)
    said = ', '.join(f'{a["word"]} ${{{a["say"]}}}' for a in assets)
    imports = ''.join(f'{name}, ' for name in SERVE_IMPORTS)
    main.write_text(main.read_text()
                    .replace('Window, attach } from "./wgf-typed.js";', f'Window, {imports}attach }} from "./wgf-typed.js";')
                    .replace('let flips = 0;\n', 'let flips = 0;\n' + declared)
                    .replace('    world = Layer2d.create();\n', '    world = Layer2d.create();\n' + made)
                    .replace('`hello, frame ${frames}`', f'`hello, frame ${{frames}}; {said}`'))
    text = main.read_text()
    if any(a['make'] not in text or a['say'] not in text for a in assets) or 'Cubemap, ' not in text:
        return problem('wgf serve: the template\'s main.js changed; give the check its assets again', '')
    sys.path.insert(0, str(ROOT / 'tools' / 'wgf'))
    import game as games  # the tool's own module: its page runner
    port = browser.free_port()
    process = subprocess.Popen([sys.executable, str(WGF), 'serve', '--port', str(port)],
                               cwd=game, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
    served = []
    threading.Thread(target=lambda: served.extend(process.stdout), daemon=True).start()
    kinds = ', '.join(a['file'] for a in assets)
    try:
        if not wait(lambda: any(' at http://' in line for line in served), 600):
            return problem('wgf serve: never reported where it serves', ''.join(served))
        # the steps, each begun by a line of the page's: code edited, then assets saved
        state = {'step': 'code', 'before': 0, 'first': {}, 'last': {}}
        said = re.compile(r'(hello|reloaded), frame (\d+); (.*)')

        def on_line(line):
            m = said.search(line)
            if not m:
                return False
            word, frame = m.group(1), int(m.group(2))
            values = {name: int(value) for name, value in re.findall(r'(\w+) (-?\d+)', m.group(3))}
            if any(a['word'] not in values for a in assets):
                return False
            state['last'] = values
            first = all(a['was'](values[a['word']]) for a in assets)
            changed = bool(state['first']) and all(a['now'](values[a['word']], state['first'][a['word']])
                                                   for a in assets)
            if state['step'] == 'code' and word == 'hello' and frame >= 120 and first:
                state['first'] = values
                state['before'] = frame
                state['step'] = 'reloaded'
                main.write_text(main.read_text().replace('`hello, frame ${frames}', '`reloaded, frame ${frames}'))
            elif state['step'] == 'reloaded' and word == 'reloaded':
                state['after'] = frame
                state['step'] = 'assets'
                write_assets(game, assets, 'changed')
            elif state['step'] == 'assets' and changed:
                state['step'] = 'shown'
                return True
            return False

        lines = games.run_page_url(f'http://127.0.0.1:{port}/index.html', until=(), timeout=360, on_line=on_line,
                                   echo=False)
        log = '\n'.join(lines) + ''.join(served)
        if state['step'] == 'code':
            return problem(f'wgf serve: the page never said hello with its first assets ({kinds}); last, '
                           f'{state["last"]}', log)
        if state['step'] == 'reloaded':
            return problem('wgf serve: the edit never reached the page', log)
        if state['after'] >= state['before']:
            return problem(f'wgf serve: the page went on counting, to {state["after"]} from {state["before"]}, with '
                           'the new code: it took it on without loading again', log)
        if state['step'] == 'assets':
            return problem(f'wgf serve: the saved assets never all showed in the page; first {state["first"]}, last '
                           f'{state["last"]}', log)
        print(f'check_cli: serve: edited at frame {state["before"]}; the page loaded again and the new code reported so '
              f'at frame {state["after"]}; {len(assets)} assets saved ({kinds}), and it loaded again with them')
        return True
    finally:
        process.terminate()
        try:
            process.wait(20)
        except subprocess.TimeoutExpired:
            process.kill()


def step_export(game):
    """The web export: a trimmed host and binding, smoke-tested in a browser; a desktop one
    refused."""
    why = needs(browser_too=True)
    if why:
        return why
    code, out = wgf(game, 'export', '--autopilot', 'smoke.autopilot', timeout=1800)
    site = game / 'export' / 'web'
    if code != 0 or 'web export: smoke.autopilot PASS' not in out or not (site / 'wgf-host.wasm').exists():
        return problem('wgf export: the web export failed', out)
    full = json.loads((ROOT / 'hosts' / 'web' / 'exports.json').read_text())['exports']
    calls = [line for line in out.splitlines() if 'calls in its host' in line]
    count = int(calls[0].split('web export: ')[1].split(' calls')[0]) if calls else len(full)
    if not count < len(full) / 10:
        return problem(f'wgf export: the host wasn\'t trimmed ({count} of {len(full)} calls)', out)
    if not (site / 'assets' / 'manifest.json').exists() or (game / 'assets' / 'manifest.json').exists():
        return problem('wgf export: the web export\'s assets don\'t have a manifest, or the game\'s were written', out)
    if not (site / 'libwgf-THIRD_PARTY_NOTICES.md').is_file():
        return problem('wgf export: libwgf\'s third-party notices aren\'t in the export', out)
    if (game / 'export' / 'desktop').exists():
        return problem('wgf export: a desktop export was created')
    if any(path.is_symlink() for path in game.joinpath('export').rglob('*')):
        return problem('wgf export: a link in the export, which a copy elsewhere would break')
    sizes = [line for line in out.splitlines() if 'KB gzipped in all' in line]
    code, refused = wgf(game, 'export', '--desktop')
    if code == 0:
        return problem('wgf export --desktop: a JS game\'s desktop export wasn\'t refused', refused)
    print(f'check_cli: export: {count} of {len(full)} calls in the host, '
          f'{sizes[0].split("; ")[-1] if sizes else ""}, its manifests written, flown by --autopilot; '
          'a desktop export refused')
    return True


def wait(predicate, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if predicate():
            return True
        time.sleep(0.2)
    return False


def step_langs(game):
    """A C application created by `wgf new --lang c`, built with CMake and run headless; a language
    the tool doesn't generate refused."""
    code, out = wgf(game.parent, 'new', str(game.parent / 'clitest-none'), '--lang', 'cobol')
    if code == 0 or (game.parent / 'clitest-none').exists():
        return problem('wgf new --lang cobol: a language the tool doesn\'t generate wasn\'t refused', out)
    if shutil.which('cmake') is None:
        return 'no cmake'
    variant = variants.native('debug-headless')
    try:
        examples.prepare(variant)
    except RuntimeError as e:
        return str(e)
    name = f'{NAME}-c'
    made = game.parent / name
    code, out = wgf(game.parent, 'new', str(made), '--lang', 'c')
    if code != 0:
        return problem('wgf new --lang c failed', out)
    text = (made / 'src' / 'main.c').read_text() + (made / 'CMakeLists.txt').read_text()
    if name not in text or '@NAME@' in text:
        return problem('wgf new --lang c: its name isn\'t in its files')
    build = made / 'build'
    for command in (['cmake', '-S', str(made), '-B', str(build), '-DWGF_HEADLESS=ON'],
                    ['cmake', '--build', str(build)]):
        done = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace',
                              env=examples.environment())
        if done.returncode != 0:
            return problem(f'c: {" ".join(command[:2])} failed', done.stdout)
    applications = [p for p in build.rglob(name + ('.exe' if os.name == 'nt' else ''))
                if p.is_file() and os.access(p, os.X_OK)]
    if not applications:
        return problem('c: no application built')
    ran = subprocess.run([str(applications[0])], cwd=applications[0].parent, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True, errors='replace', timeout=120,
                         env=dict(os.environ, LIBWGF_HEADLESS_FRAMES='120'))
    if ran.returncode != 0 or 'hello, frame 120' not in ran.stdout or '[ERROR]' in ran.stdout:
        return problem(f'c: its run didn\'t end well (exit {ran.returncode})', ran.stdout)
    if not (applications[0].parent / 'assets' / 'CREDITS.md').is_file():
        return problem('c: its assets aren\'t beside it')
    if not (applications[0].parent / 'libwgf-THIRD_PARTY_NOTICES.md').is_file():
        return problem('c: libwgf\'s third-party notices aren\'t beside it')
    print('check_cli: langs: C created, built with CMake, and run; a language the tool doesn\'t generate refused',
          flush=True)
    return True


def step_android(game):
    """A C application created by `wgf new --lang c`, built for Android against the staged
    android-arm64-debug: its APK packed by the build, and on a device installed and started."""
    if shutil.which('cmake') is None:
        return 'no cmake'
    if android.ndk() is None:
        return 'no Android NDK: ANDROID_HOME, with cmake/android-ndk-version.txt\'s'
    if android.build_tool('aapt2') is None or android.platform_jar() is None:
        return f'no build-tools {android.BUILD_TOOLS} or {android.PLATFORM} in the Android SDK'
    if shutil.which('java') is None or shutil.which('keytool') is None:
        return 'no JDK'
    try:
        examples.prepare('android-arm64-debug')
    except RuntimeError as e:
        return str(e)
    name = f'{NAME}-android'
    made = game.parent / name
    code, out = wgf(game.parent, 'new', str(made), '--lang', 'c')
    if code != 0:
        return problem('wgf new --lang c failed', out)
    build = made / 'build-android'
    toolchain = Path(variants.home()) / 'cmake' / 'android.cmake'
    for command in (['cmake', '-S', str(made), '-B', str(build), f'-DCMAKE_TOOLCHAIN_FILE={toolchain}',
                     '-DCMAKE_BUILD_TYPE=Debug'],
                    ['cmake', '--build', str(build)]):
        done = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace',
                              env=examples.environment())
        if done.returncode != 0:
            return problem(f'android: {" ".join(command[:2])} failed', done.stdout)
    apk = build / f'{name}.apk'
    if not apk.is_file():
        return problem(f'android: the build didn\'t pack {apk.name}')
    with zipfile.ZipFile(apk) as packed:
        inside = set(packed.namelist())
    for wanted in (f'lib/arm64-v8a/lib{name}.so', 'assets/assets/CREDITS.md', 'AndroidManifest.xml'):
        if wanted not in inside:
            return problem(f'android: {apk.name} lacks {wanted}')
    adb = android.find_adb()
    if adb is None or not android.device_ready(adb):
        print(f'check_cli: android: {apk.name} packed; not started (adb sees no device)', flush=True)
        return True
    subprocess.run([adb, 'logcat', '-c'], capture_output=True)
    done = subprocess.run(['cmake', '--build', str(build), '--target', f'{name}_start'], stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, errors='replace', env=examples.environment())
    if done.returncode != 0:
        return problem('android: its _start target failed', done.stdout)
    log = ['']

    def read():
        log[0] = subprocess.run([adb, 'logcat', '-d', '-s', 'libwgf'], capture_output=True, text=True,
                                errors='replace').stdout
        return 'hello, frame 120' in log[0]
    ran = wait(read, 30)
    package = 'org.libwgf.' + name.replace('-', '_')
    subprocess.run([adb, 'shell', 'am', 'force-stop', package], capture_output=True)
    subprocess.run([adb, 'uninstall', package], capture_output=True)
    if not ran:
        return problem('android: its log didn\'t reach frame 120 on the device', log[0])
    if '[ERROR]' in log[0]:
        return problem('android: it logged an error on the device', log[0])
    print(f'check_cli: android: {apk.name} packed, installed, and run to frame 120 on the device', flush=True)
    return True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--only', help='comma-separated steps: ' + ', '.join(STEPS) + ' (new always runs first)')
    ap.add_argument('--keep', action='store_true', help='keep the game created, to look at')
    args = ap.parse_args()
    chosen = args.only.split(',') if args.only else list(STEPS)
    for name in chosen:
        if name not in STEPS:
            print(f'check_cli: no step "{name}" ({", ".join(STEPS)})', file=sys.stderr)
            return 2
    base = Path(variants.work(variants.native('debug-headless'))) / 'check_cli'
    if base.exists():
        shutil.rmtree(base)
    base.mkdir(parents=True)
    game = base / NAME
    skipped, failed = [], []
    if needs() is None:  # the wgf tool builds against what is staged, never staging itself
        try:
            examples.prepare_games()
        except RuntimeError as e:
            print(f'check_cli: FAIL (staging the web variants: {e})')
            return 1
    for name in ['new'] + [s for s in chosen if s != 'new']:
        print(f'== {name}', flush=True)
        if name == 'new':
            outcome = step_new(base, game)
        else:
            outcome = globals()[f'step_{name}'](game)
        if isinstance(outcome, str):
            print(f'check_cli: SKIPPING {name} ({outcome})', flush=True)
            skipped.append(f'{name} ({outcome})')
        elif not outcome:
            failed.append(name)
            if name == 'new':
                break
    if not args.keep and not failed:
        shutil.rmtree(base, ignore_errors=True)
    note = f'; skipped: {", ".join(skipped)}' if skipped else ''
    if failed:
        print(f'check_cli: FAIL ({", ".join(failed)}){note}')
        return 1
    print(f'check_cli: PASS{note}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
