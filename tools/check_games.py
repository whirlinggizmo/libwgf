#!/usr/bin/env python3
"""Check every game in games/: its generated files current, its playthrough autopilot
passing headless and in a browser, and its exports created, smoke-tested, and the web one
within the game's size budget.

    tools/check_games.py [--only STEP[,STEP...]] [game ...]

For each game (default: every games/<name>/ with a wgf.json), with the wgf tool, run in
the game's directory as a developer would:
  generated   tools/gen_sounds.py --check, for a game whose sounds it generates, the racer's
              games/racer/tools/gen_track.py --check, its track, and Wardens'
              games/wardens/tools/pack_shaders.py --check, its packed shaders
  playthrough wgf autopilot <its playthrough>, headless under node on the headless web host:
              wgf.json's "playthrough" in its autopilot folder, playthrough.autopilot by default
  browser     the same in a headless browser (wgf autopilot --web), or the autopilot
              BROWSER_FLIGHTS names for a game whose playthrough a software renderer can't
              fly in time
  web         wgf export --web: the trimmed host, the budget, the smoke run in a browser
A game is JS, so it doesn't have a desktop export.

A step that can't run here (no node, Emscripten, or browser) prints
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
import browser  # noqa: E402
import examples  # noqa: E402
import webhost  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
GAMES = ROOT / 'games'
WGF = ROOT / 'wgf'
STEPS = ('generated', 'playthrough', 'browser', 'web')
GENERATORS = {'asteroids': ['tools/gen_sounds.py', '--check'], 'racer': ['games/racer/tools/gen_track.py', '--check'],
              'wardens': ['games/wardens/tools/pack_shaders.py', '--check']}

# A game's browser step flies this autopilot in place of its playthrough, and why, and the seconds
# it is given: CI's browser draws with a software renderer. The racer's full lap (2,600 frames,
# its sun casting) ran past the run's 1,002 s there; its bench run (the lap's first 600 frames,
# the start and two checkpoints) is flown instead, and the lap stays the headless playthrough's.
# Its Racing Kit track (part 6: 275 pieces, its files streamed at the start) ran past the 350 s
# autopilot allows 750 frames on CI's runner (147 s here, the build included): it is given 900.
BROWSER_FLIGHTS = {'racer': ('bench.autopilot', "its full lap, shadows and all, is past a software renderer's "
                                                "time; the headless playthrough flies it", 900),
                   'wardens': ('smoke.autopilot', "its playthrough, a crowd of skinned enemies to the first level, is past a "
                                                  "software renderer's time; the headless playthrough flies it", 600)}


def games(names, folder=GAMES):
    """The games named, or every one: each folder with a wgf.json."""
    found = [d.name for d in sorted(folder.iterdir()) if (d / 'wgf.json').exists()] if folder.is_dir() else []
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


def why_not(step):
    """Why `step` can't run here, or None: a playthrough runs under node on the headless web
    host, a browser step and an export in a browser."""
    if step == 'generated':
        return None
    try:
        webhost.emcc()
    except RuntimeError as e:
        return str(e)
    if step == 'playthrough':
        return 'no node on PATH' if shutil.which('node') is None else None
    try:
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
        if 'pack_shaders.py' in command[0]:  # it runs the staged wgf-pack-shader: prepared first
            try:
                examples.pack_shader()
            except RuntimeError as e:
                return False, f'no wgf-pack-shader: {e}'
        # a game's own tool finds the libwgf it runs against by WGF_HOME, this checkout's dist/
        done = subprocess.run([sys.executable, *command], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, env=examples.environment())
        return done.returncode == 0, done.stdout.strip()
    if step == 'playthrough':
        code, out = wgf(game_dir, 'autopilot', playthrough(game_dir))
        return code == 0 and 'PASS' in out.splitlines()[-1], out
    if step == 'browser':
        flight = BROWSER_FLIGHTS.get(name)
        path = playthrough(game_dir)
        if flight is not None:
            path = f'{path.rsplit("/", 1)[0]}/{flight[0]}'
            print(f'check_games: {name} browser flies {flight[0]}: {flight[1]}')
        timeout = ['--timeout', str(flight[2])] if flight is not None else []
        code, out = wgf(game_dir, 'autopilot', path, '--web', *timeout)
        return code == 0 and 'PASS' in out.splitlines()[-1], out
    code, out = wgf(game_dir, 'export', '--web')
    return code == 0 and 'web export: smoke PASS' in out, out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('games', nargs='*', help='the games to check (default: every one)')
    ap.add_argument('--only', help='comma-separated steps: ' + ', '.join(STEPS))
    args = ap.parse_args()
    folder = GAMES
    steps = args.only.split(',') if args.only else list(STEPS)
    for step in steps:
        if step not in STEPS:
            print(f'check_games: no step "{step}" ({", ".join(STEPS)})', file=sys.stderr)
            return 2
    skipped, failed = [], []
    # the wgf tool builds against what is staged, never staging itself: each step's variant first
    staged = [variant for step, variant in (('playthrough', 'headless'), ('browser', 'page'), ('web', 'export'))
              if step in steps and why_not(step) is None]
    try:
        examples.prepare_games(staged)
    except RuntimeError as e:
        print(f'check_games: FAIL (staging the web variants: {e})')
        return 1
    for name in games(args.games, folder):
        for step in steps:
            print(f'== {name}: {step}', flush=True)
            why = why_not(step)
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
