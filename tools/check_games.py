#!/usr/bin/env python3
"""Check every game in games/: its generated files current, its playthrough autopilot
passing headless and in a browser, and its exports made, smoke-tested, and the web one
within the game's size budget.

    tools/check_games.py [--examples] [--js] [--only STEP[,STEP...]] [game ...]

For each game (default: every games/<name>/ with a wgf.json), with the wgf tool, run in
the game's directory as a developer would:
  generated   tools/gen_sounds.py --check, for a game whose sounds it makes, the racer's
              games/racer/tools/gen_track.py --check, its track, and Wardens'
              games/wardens/tools/pack_shaders.py --check, its packed shaders
  playthrough wgf autopilot <its playthrough>, headless: wgf.json's "playthrough" in its
              autopilot folder, playthrough.autopilot by default
  browser     the same in a headless browser (wgf autopilot --web), or the autopilot
              BROWSER_FLIGHTS names for a game whose playthrough a software renderer can't
              fly in time
  web         wgf export --web: the trimmed host, the budget, the smoke run in a browser
  desktop     wgf export --desktop: the release build, its smoke run in a window
A JS game (wgf.json's "lang": "js"; a port beside a game, <game>/js/, named <game>/js) flies
its playthrough headless under node on the headless web host, its browser flight its game's,
and has no desktop export. --js checks the JS games alone (CI's web job, which has Emscripten).
With --examples, the Haxe examples (examples/haxe/<name>/ with a wgf.json, each a small
game project) are checked in place of the games: the playthrough, browser, and web steps,
their playthrough their smoke.autopilot (wgf.json's "playthrough").

A step that can't run here (no haxe, hxcpp, Emscripten, or browser) says
`check_games: SKIPPING <step> (<why>)`, and the last line repeats every skip. Standard
library only.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import binding  # noqa: E402
import browser  # noqa: E402
import webhost  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
GAMES = ROOT / 'games'
EXAMPLES = ROOT / 'examples' / 'haxe'
EXAMPLE_STEPS = ('playthrough', 'browser', 'web')  # an example has nothing generated, and no desktop export to keep
WGF = ROOT / 'wgf'
STEPS = ('generated', 'playthrough', 'browser', 'web', 'desktop')
GENERATORS = {'asteroids': ['tools/gen_sounds.py', '--check'], 'racer': ['games/racer/tools/gen_track.py', '--check'],
              'wardens': ['games/wardens/tools/pack_shaders.py', '--check']}

# A game's browser step flies this autopilot in place of its playthrough, and why, and the seconds
# it is given: CI's browser draws with a software renderer. The racer's full lap (2,600 frames,
# its sun casting) ran past the run's 1,002 s there; its bench run (the lap's first 600 frames,
# the start and two checkpoints) is flown instead, and the lap stays the headless playthrough's.
# Its Racing Kit track (part 6: 275 pieces, its files streamed at the start) ran past the 350 s
# autopilot gives 750 frames on CI's runner (147 s here, the build included): it is given 900.
BROWSER_FLIGHTS = {'racer': ('bench.autopilot', "its full lap, shadows and all, is past a software renderer's "
                                                "time; the headless playthrough flies it", 900),
                   'wardens': ('smoke.autopilot', "its playthrough, a crowd of skinned enemies to the first level, is past a "
                                                  "software renderer's time; the headless playthrough flies it", 600)}


def games(names, folder=GAMES):
    """The games named, or every one: each folder with a wgf.json, and a JS port beside a game
    (<game>/js/, named <game>/js)."""
    found = []
    for d in sorted(folder.iterdir()) if folder.is_dir() else []:
        found += [d.name] if (d / 'wgf.json').exists() else []
        found += [f'{d.name}/js'] if (d / 'js' / 'wgf.json').exists() else []
    for name in names:
        if name not in found:
            where = folder.relative_to(ROOT).as_posix()
            raise SystemExit(f'check_games: no game "{name}" in {where}/ ({", ".join(found) or "none"})')
    return names or found


def wgf(game_dir, *args, timeout=1800):
    done = subprocess.run([sys.executable, str(WGF), *args], cwd=game_dir, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, errors='replace', timeout=timeout)
    return done.returncode, done.stdout


def playthrough(game_dir):
    """The game's playthrough autopilot, relative to it: wgf.json's "playthrough" in its
    autopilot folder (playthrough.autopilot by default)."""
    data = json.loads((game_dir / 'wgf.json').read_text(encoding='utf-8'))
    return f'{data.get("autopilot", "autopilot")}/{data.get("playthrough", "playthrough.autopilot")}'


def is_js(game_dir):
    return json.loads((game_dir / 'wgf.json').read_text(encoding='utf-8')).get('lang') == 'js'


def why_not(step, game_dir=None):
    """Why `step` can't run here, or for the game in `game_dir`, or None. A JS game's headless
    playthrough runs under node on the headless web host; it has no desktop build."""
    if step == 'generated':
        return None
    js = game_dir is not None and is_js(game_dir)
    if js and step == 'desktop':
        return 'a JS game has no desktop build'
    if js and step == 'playthrough':
        if shutil.which('node') is None:
            return 'no node on PATH'
        try:
            webhost.emcc()
        except RuntimeError as e:
            return str(e)
        return None
    if not js and binding.haxe() is None:
        return 'no haxe on PATH'
    if step in ('playthrough', 'desktop') and not binding.has_hxcpp():
        return f'no hxcpp: {binding.hxcpp.ensure()}'
    if step in ('browser', 'web'):
        try:
            webhost.emcc()
            browser.find_browser()
        except RuntimeError as e:
            return str(e)
    return None


def run_step(name, step, folder=GAMES):
    game_dir = folder / name
    if step == 'generated':
        command = GENERATORS.get(name)
        if command is None:
            return True, 'nothing generated'
        # a game's own tool finds the libwgf it runs against by LIBWGF (the racer's), else where its author keeps it
        done = subprocess.run([sys.executable, *command], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, env={**os.environ, 'LIBWGF': str(ROOT)})
        return done.returncode == 0, done.stdout.strip()
    if step == 'playthrough':
        code, out = wgf(game_dir, 'autopilot', playthrough(game_dir))
        return code == 0 and 'PASS' in out.splitlines()[-1], out
    if step == 'browser':
        flight = BROWSER_FLIGHTS.get(name.split('/')[0])  # a JS port flies its game's
        path = playthrough(game_dir)
        if flight is not None:
            path = f'{path.rsplit("/", 1)[0]}/{flight[0]}'
            print(f'check_games: {name} browser flies {flight[0]}: {flight[1]}')
        timeout = ['--timeout', str(flight[2])] if flight is not None else []
        code, out = wgf(game_dir, 'autopilot', path, '--web', *timeout)
        return code == 0 and 'PASS' in out.splitlines()[-1], out
    if step == 'web':
        code, out = wgf(game_dir, 'export', '--web')
        return code == 0 and 'web export: smoke PASS' in out, out
    code, out = wgf(game_dir, 'export', '--desktop')
    return code == 0 and ('desktop export: smoke PASS' in out or 'desktop export: SKIPPING' in out), out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('games', nargs='*', help='the games to check (default: every one)')
    ap.add_argument('--only', help='comma-separated steps: ' + ', '.join(STEPS))
    ap.add_argument('--examples', action='store_true', help='check the Haxe examples (examples/haxe/) instead')
    ap.add_argument('--js', action='store_true', help='only the JS games (a JS port beside a game: <game>/js/)')
    args = ap.parse_args()
    folder = EXAMPLES if args.examples else GAMES
    steps = args.only.split(',') if args.only else list(EXAMPLE_STEPS if args.examples else STEPS)
    for step in steps:
        if step not in STEPS:
            print(f'check_games: no step "{step}" ({", ".join(STEPS)})', file=sys.stderr)
            return 2
    skipped, failed = [], []
    for name in [n for n in games(args.games, folder) if not args.js or is_js(folder / n)]:
        for step in steps:
            print(f'== {name}: {step}', flush=True)
            why = why_not(step, folder / name)
            if why:
                print(f'check_games: SKIPPING {name} {step} ({why})', flush=True)
                skipped.append(f'{name} {step} ({why})')
                continue
            ok, out = run_step(name, step, folder)
            summary = [line for line in out.splitlines()
                       if line.startswith('wgf: ') or 'wgf_autopilot: PASS' in line or 'gen_sounds' in line]
            print('\n'.join(summary[-4:]) if ok else '\n'.join(out.strip().splitlines()[-30:]), flush=True)
            print(f'check_games: {name} {step}: {"PASS" if ok else "FAIL"}', flush=True)
            if not ok:
                failed.append(f'{name} {step}')
    note = f'; skipped: {", ".join(skipped)}' if skipped else ''
    if failed:
        print(f'check_games: FAIL ({", ".join(failed)}){note}')
        return 1
    print(f'check_games: PASS{note}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
