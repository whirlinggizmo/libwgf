"""The wgf tool: create, build, run, check, serve, and export a libwgf game.

    wgf new <dir> [--name NAME] [--lang js|c]
                                         a game, from libwgf's template for its language
                                         (templates/<lang>/; JS by default). The other
                                         commands are a JS game's (in a page, or headless
                                         under node on the headless web host; it doesn't have a
                                         desktop build); a C one builds with CMake, as its
                                         README states
    wgf build [--web|--headless] [--release]
                                         the game, into build/<target>/ (default web)
    wgf run [--frames N] [--autopilot FILE] [--no-build]
                                         the game headless under node; --frames ends it
                                         after N frames
    wgf autopilot FILE [--web] [--screenshots DIR] [--timeout S] [--no-build]
                                         the game flown by an autopilot file (its inputs
                                         at frames, its expectations: app's format),
                                         headless or in a browser: PASS or FAIL, as its
                                         exit code reports, and why when it fails (the
                                         first reason on the FAIL line itself);
                                         --screenshots saves a --web run's named ones
    wgf screenshot [--frame N] [--autopilot FILE] [--out FILE] [--timeout S] [--no-build]
                                         the web build at frame N, in a headless browser,
                                         saved as a PNG (default build/screenshot.png);
                                         --timeout as autopilot's
    wgf dump [--frame N] [--autopilot FILE] [--no-build]
                                         the ecs's world at frame N, as a scene file's text,
                                         from a headless run
  (screenshot's and dump's --autopilot flies the game there first: the file's inputs up
  to the frame, which is the file's end when --frame isn't given)
    wgf inspect SELECTOR [--frame N] [--limit N] [--autopilot FILE] [--no-build]
                                         the actors SELECTOR matches at frame N (default 60),
                                         their components' values, from a headless run
    wgf watch SELECTOR KEY... [--from F] [--frames N] [--every K] [--until COND]
              [--around COND [--window B,A]] [--rows N] [--autopilot FILE] [--no-build]
                                         KEY's values for the actors SELECTOR matches, over
                                         N frames from F, summed up (first, last, min, max,
                                         mean, when they changed) with a table of frames;
                                         --until "<key> <op> <value>" the first frame it
                                         holds, and that actor's values; --around COND
                                         the same found every K, then every frame around it
                                         (tools/wgf/dumps.py states selectors and keys: a
                                         component's field, up, tilt, speed, probe.<name>,
                                         js:<expression>, a JS game's state at each frame)
    wgf serve [--port N] [--no-reload]
                                         the game in a browser, rebuilt as a module, a
                                         shader, or an asset is saved, and the page loaded
                                         again; --no-reload: rebuilt only, the page left
    wgf export [--web] [--out DIR] [--autopilot FILE] [--keep-autopilot]
                                         export/web: a static folder with a trimmed host
                                         and binding, every JS file minified, its assets'
                                         manifests written (gen_manifest.py), smoke-tested
                                         and checked against the game's size budget; --autopilot
                                         flies it with FILE, not the smoke run; it ships
                                         without the autopilot's runner (smoke-tested with
                                         it) unless --keep-autopilot, and without reload

An autopilot FILE flown is a path, or a file in the game's autopilot folder by its name
(`wgf autopilot lap.autopilot`), as wgf.json's "playthrough" names one.

Run it in a game's directory (or below): the game is the wgf.json there or above. Every
command but new and serve exits 0 when it did what it states, and non-zero, stating why,
when it didn't. Standard library only.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import devserver  # noqa: E402
import dumps  # noqa: E402
import game as games  # noqa: E402  (which places tools/ on the path, for the two below)
import webhost  # noqa: E402

ROOT = games.ROOT
TEMPLATES = ROOT / 'templates'
LANGS = ('js', 'c')  # each a folder of TEMPLATES


def say(text):
    print(f'wgf: {text}', flush=True)


def launcher():
    """How to run this wgf from anywhere: `wgf` when it is the one on PATH, else its path
    (on Windows wgf.cmd's, the launcher that finds Python, since Windows doesn't run a script
    by its first line)."""
    found = shutil.which('wgf')
    mine = ROOT / ('wgf.cmd' if os.name == 'nt' else 'wgf')
    if found and Path(found).resolve() == mine.resolve():
        return 'wgf'
    return str(mine)


# ---- new -------------------------------------------------------------------------------

def cmd_new(args):
    dest = Path(args.dir).resolve()
    name = args.name or dest.name
    if not name.replace('-', '').replace('_', '').isalnum():
        raise games.GameError(f'"{name}" isn\'t a name of letters, digits, - and _ (--name)')
    if dest.exists() and any(dest.iterdir()):
        raise games.GameError(f'{dest} isn\'t empty: a game starts in a new directory')
    template = TEMPLATES / args.lang
    for path in sorted(template.rglob('*')):
        target = dest / path.relative_to(template)
        if path.is_dir():
            target.mkdir(parents=True, exist_ok=True)
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        try:
            text = path.read_text(encoding='utf-8')
            text = text.replace('@NAME@', name)
            target.write_text(text, encoding='utf-8')
        except UnicodeDecodeError:
            shutil.copyfile(path, target)
    if args.lang == 'js':
        say(f'{name} created in {dest}: `cd {dest} && {launcher()} serve` runs it in a browser, reloading as you save')
    else:
        say(f'{name} created in {dest}, in C: `cd {dest} && cmake -B build && '
            f'cmake --build build` builds it against the libwgf WGF_HOME names (its README explains more)')
    return 0


# ---- build and run ---------------------------------------------------------------------

def target_of(args, default='web'):
    for target in games.TARGETS:
        if getattr(args, target, False):
            return target
    return default


def cmd_build(args):
    game = games.find()
    target = target_of(args)
    if target == 'web':
        out = games.build_web(game, release=args.release)
        say(f'{game.name} for the web in {out} (its page: index.html)')
    else:
        out = games.build_js_headless(game)
        say(f'{game.name} headless, for node, in {out}')
    return 0


def run_headless(game, build, autopilot=None, timeout=600, echo=True, query=None, watch_js=None):
    """The game run headless under node on the headless web host, flown by `autopilot` (its
    text) if given, `query` its page's query, `watch_js`'s expressions evaluated at each dump.
    (Exit code, what it printed.)"""
    out = game.build_dir('headless')
    if build:
        out = games.build_js_headless(game)
    elif not (out / 'wgf-host-headless.js').exists():
        raise games.GameError(f'no headless build ({out}): run without --no-build')
    return games.run_js_node(out, game, autopilot, timeout=timeout, echo=echo, query=query, watch_js=watch_js)


def verdict(output, flown):
    """Exit code of a run from what it logged: its autopilot's PASS or FAIL; without
    one, any error fails it."""
    result = games.judged(output)
    if flown:
        return 0 if result else 1
    return 1 if result is False else 0


def autopilot_file(game, given):
    """The autopilot file a command names: the path as given, else the file of that name in
    the game's autopilot folder (as wgf.json's "playthrough" names one); found before
    anything is built."""
    if given is None:
        return None
    path = Path(given)
    if not path.is_file() and (game.autopilot / given).is_file():
        path = game.autopilot / given
    if not path.is_file():
        raise games.GameError(f'no autopilot file {given} (nor {game.autopilot / given})')
    return path.resolve()


def cmd_run(args):
    game = games.find()
    args.autopilot = autopilot_file(game, args.autopilot)
    autopilot = None
    if args.autopilot:
        autopilot = Path(args.autopilot).read_text(encoding='utf-8')
    elif args.frames:
        autopilot = games.frames_autopilot(args.frames)
    code, output = run_headless(game, not args.no_build, autopilot, query=args.query)
    return code or verdict(output, autopilot is not None)


def flown_to(path, frame, command, after):
    """An autopilot that flies the file at `path` (if any) to `frame` -- the file's end
    when `frame` is None -- then does `command` there, and ends `after` frames on. The
    file's own end is left out, and so are its own screenshot and dump lines, which would
    fire first and win over this one's; how many were left out is reported. (Its text, the
    frame.)"""
    lines, end, dropped = ['wgf-autopilot 1'], None, 0
    if path:
        for line in Path(path).read_text(encoding='utf-8').splitlines()[1:]:
            words = line.split('#', 1)[0].split()
            if len(words) >= 3 and words[0] == 'at' and words[2] == 'end':
                end = int(words[1])
                continue
            if len(words) >= 3 and words[0] == 'at' and words[2] in ('screenshot', 'dump'):
                dropped += 1
                continue
            lines.append(line)
    if dropped:
        say(f'{path}: its own {dropped} screenshot or dump line(s) left out, so the one requested is the one created')
    at = frame if frame is not None else (end if end is not None else 60)
    lines += [f'at {at} {command}', f'at {at + after} end']
    return '\n'.join(lines) + '\n', at


def web_dir(game, build):
    out = game.build_dir('web')
    if build:
        return games.build_web(game)
    if not (out / 'index.html').exists():
        raise games.GameError(f'no web build ({out}): run without --no-build')
    return out


def window_size(text):
    """--size's WIDTHxHEIGHT as (width, height), each 64 to 4096."""
    try:
        w, h = (int(n) for n in text.lower().split('x'))
    except ValueError:
        raise argparse.ArgumentTypeError(f'"{text}" isn\'t WIDTHxHEIGHT (640x360)')
    if not (64 <= w <= 4096 and 64 <= h <= 4096):
        raise argparse.ArgumentTypeError(f'{text}: each side is 64 to 4096')
    return w, h


def cmd_autopilot(args):
    game = games.find()
    autopilot = autopilot_file(game, args.file).read_text(encoding='utf-8')
    if args.web:
        site = web_dir(game, not args.no_build)
        shots = Path(args.screenshots).resolve() if args.screenshots else game.root / 'build' / 'screenshots'
        lines = games.run_page(site, 'index.html', autopilot, screenshots=shots,
                               timeout=args.timeout or games.autopilot_seconds(autopilot), query=args.query,
                               size=args.size)
        result = games.judged(lines)
    else:
        code, output = run_headless(game, not args.no_build, autopilot, timeout=args.timeout or 600, query=args.query)
        lines = output.splitlines()
        result = games.judged(output) if code == 0 else False
    if result:
        say(f'autopilot {args.file}: PASS')
        return 0
    why = games.why_failed(lines)
    for line in why:
        say(f'autopilot {args.file}: {line}')
    more = f' (and {len(why) - 1} more above)' if len(why) > 1 else ''
    say(f'autopilot {args.file}: FAIL: {why[0].strip()}{more}')  # the reason retained with the verdict
    return 1


def cmd_screenshot(args):
    game = games.find()
    args.autopilot = autopilot_file(game, args.autopilot)
    site = web_dir(game, not args.no_build)
    out = Path(args.out).resolve() if args.out else game.root / 'build' / 'screenshot.png'
    out.parent.mkdir(parents=True, exist_ok=True)
    if out.exists():
        out.unlink()
    autopilot, frame = flown_to(args.autopilot, args.frame, 'screenshot shot', 60)
    timeout = args.timeout or games.autopilot_seconds(autopilot)
    lines = games.run_page(site, 'index.html', autopilot, screenshot=out, echo=False, timeout=timeout,
                           query=args.query, size=args.size)
    if not out.exists():
        if any('nothing ended the run within' in line for line in lines):
            raise games.GameError(f'no screenshot: frame {frame} wasn\'t reached within {timeout:g} s (a slow browser '
                                  'draws a few frames a second): give it longer with --timeout, or draw fewer '
                                  'pixels with --size 512x288')
        errors = [line for line in lines if '[ERROR]' in line or '[FATAL]' in line]
        raise games.GameError(f'no screenshot: the page ended before frame {frame}' +
                              (f': {errors[0].strip()}' if errors else ''))
    say(f'frame {frame} saved: {out}')
    return 0


def cmd_dump(args):
    game = games.find()
    args.autopilot = autopilot_file(game, args.autopilot)
    autopilot, frame = flown_to(args.autopilot, args.frame, 'dump', 0)
    code, output = run_headless(game, not args.no_build, autopilot, echo=False, query=args.query)
    text = games.dumped(output)
    if code != 0 or 'wgf_autopilot: DUMP ecs BEGIN' not in output:
        if code != 0:
            print(output)
        raise games.GameError(f'no dump at frame {frame}: the run ended early, or the game doesn\'t have entities '
                              '(an ecs to dump)' if code == 0 else f'the run failed (exit {code})')
    print(text)
    return 0


def watched_run(args, frames):
    """The game run headless with a dump after each of `frames`, flown by its --autopilot if
    given: the worlds dumped ({frame: actors})."""
    game = games.find()
    path = autopilot_file(game, args.autopilot)
    base = Path(path).read_text(encoding='utf-8') if path else None
    keys = list(getattr(args, 'keys', None) or [])
    keys += [dumps.condition(c)[0] for c in (getattr(args, 'until', None), getattr(args, 'around', None)) if c]
    expressions = list(dict.fromkeys(k[3:] for k in keys if k.startswith('js:')))
    code, output = run_headless(game, not args.no_build, dumps.autopilot(base, frames), echo=False, query=args.query,
                                watch_js=expressions)
    found = dumps.worlds(output, expressions)
    if not found:
        if code != 0:
            print(output)
        raise games.GameError('nothing dumped: the run ended early, or the game doesn\'t have entities (an ecs '
                              'to dump)' if code == 0 else f'the run failed (exit {code})')
    return found


def window_pair(text):
    try:
        before, after = (int(part) for part in text.split(','))
    except ValueError:
        raise argparse.ArgumentTypeError('BEFORE,AFTER: two whole numbers of frames') from None
    if before < 0 or after < 0:
        raise argparse.ArgumentTypeError('BEFORE,AFTER: not below 0')
    return before, after


def cmd_inspect(args):
    frame = args.frame if args.frame is not None else 60
    found = watched_run(args, [frame])
    world = found.get(frame, [])
    actors = dumps.select(world, args.selector)
    print(f'frame {frame}: {len(actors)} of {len(world)} actor(s) match {args.selector}')
    for actor in actors[:args.limit]:
        print('\n'.join(actor['lines']))
    if len(actors) > args.limit:
        print(f'(and {len(actors) - args.limit} more: --limit)')
    return 0


def cmd_watch(args):
    if args.every < 1 or args.frames < 1:
        raise games.GameError('--frames and --every are at least 1')
    frames = list(range(args.start, args.start + args.frames, args.every))
    for given in (args.until, args.around):
        if given:
            dumps.condition(given)  # refused before anything runs
    found = watched_run(args, frames)
    if args.around:
        frame, _ = dumps.until(found, args.selector, args.around)
        if frame is None:
            print(f'around {args.around}: never, in frames {min(found)} to {max(found)} every {args.every}')
            return 1
        before, after = args.window
        start = max(0, frame - args.every - before)
        print(f'around {args.around}: first at frame {frame} of every {args.every}; frames {start} to '
              f'{frame + after} sampled each')
        args.start, args.every = start, 1
        found = watched_run(args, list(range(start, frame + after + 1)))
    first = found[min(found)]
    single = not args.selector.startswith('@') and not any(c in args.selector for c in '*?[')
    probes_only = all(dumps.global_key(k) for k in args.keys)
    if not probes_only and not any(dumps.select(found[f], args.selector) for f in found):
        print(f'{args.selector}: no actor matches in any frame sampled ({min(found)} to {max(found)}); at frame '
              f'{min(found)}: ' + (', '.join(sorted({a["path"] or "(unnamed)" for a in first})[:20]) or 'none'))
        return 1
    print(f'{args.selector}, frames {min(found)} to {max(found)}'
          + (f', every {args.every}' if args.every > 1 else '') + f' ({len(found)} sampled)')
    for key in args.keys:
        print(f'{key}:')
        alone = single or key == 'count' or dumps.global_key(key)
        print('\n'.join(dumps.summary(dumps.series(found, args.selector, key), alone)))
    if args.rows:
        print('\n'.join(dumps.table(found, args.selector, args.keys, args.rows)))
    if args.until:
        frame, who = dumps.until(found, args.selector, args.until)
        if frame is None:
            print(f'until {args.until}: never, in the frames sampled')
            return 1
        print(f'until {args.until}: first at frame {frame}' + (f' ({who["path"] or "an unnamed actor"}):' if who else ''))
        if who:
            print('\n'.join(who['lines']))
        print(f'(its picture: wgf screenshot --frame {frame}'
              + (f' --autopilot {args.autopilot}' if args.autopilot else '') + ')')
    return 0


def cmd_serve(args):
    game = games.find()
    return devserver.Server(game, args.port, 'none' if args.no_reload else 'reload').run()


# ---- export ----------------------------------------------------------------------------

def smoke_autopilot(game):
    path = game.autopilot / 'smoke.autopilot'
    return path.read_text(encoding='utf-8') if path.exists() else games.frames_autopilot(120)


def export_web_js(game, out, autopilot=None, keep_autopilot=False):
    """The web export: its modules copied, the host and the JS
    binding trimmed to what they call (games.js_trim), every JS file of them minified (webhost.minify), with the autopilot's runner for the
    smoke test, the assets copied in with their manifests, smoke-tested in a browser, its host
    then linked again without the runner unless `keep_autopilot`, and measured against the
    budget."""
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    games.build_web(game, release=True, out=out, trimmed=True, autopilot=True)
    binding = [out / 'wgf.js', out / 'wgf-typed.js']
    try:
        webhost.minify([out / m for m in games.js_modules(game)] + binding)  # what ships is smoke-tested
    except RuntimeError as e:
        raise games.GameError(str(e))
    copy_assets(game, out)
    subprocess.run([sys.executable, ROOT / 'tools' / 'gen_manifest.py', out / 'assets', '--quiet'], check=True)
    for notice in ('LICENSE', 'THIRD_PARTY_NOTICES.md'):
        shutil.copyfile(ROOT / notice, out / f'libwgf-{notice}')
    flown = autopilot.read_text(encoding='utf-8') if autopilot else smoke_autopilot(game)
    lines = games.run_page(out, 'index.html', flown, echo=False, timeout=games.autopilot_seconds(flown))
    smoke = games.judged(lines)
    for line in lines:
        if '[ERROR]' in line or 'FAIL' in line:
            print(line)
    listing, constants, typed_used, behaviors = games.js_trim(game, out / 'exports.json', keep_autopilot)
    if not keep_autopilot:  # what ships: the same modules and assets, its host without the runner
        try:
            webhost.build(games.variant_for('web', True), listing, out, stage=False, constants=constants,
                          typed_used=typed_used, behaviors=behaviors)
            webhost.minify(binding)
        except RuntimeError as e:
            raise games.GameError(str(e))
    calls = len(json.loads(listing.read_text(encoding='utf-8'))['exports'])
    listing.unlink()
    files = [out / 'wgf-host.wasm', out / 'wgf-host.js', out / 'wgf.js', out / 'wgf-typed.js', out / 'index.html']
    files += [out / m for m in games.js_modules(game)]
    sizes = {f.relative_to(out).as_posix(): games.gzip_size(f) for f in files}
    total = sum(sizes.values())
    say(f'web export: {calls} calls in its host{"" if keep_autopilot else ", no autopilot runner"}; '
        + ', '.join(f'{name} {size / 1024:.1f} KB' for name, size in sizes.items())
        + f'; {total / 1024:.1f} KB gzipped in all')
    ok = True
    if game.budget_kb is not None and total > game.budget_kb * 1024:
        say(f'web export: FAIL: {total / 1024:.1f} KB is over the budget of {game.budget_kb} KB (wgf.json)')
        ok = False
    say(f'web export: {autopilot.name if autopilot else "smoke"} {"PASS" if smoke else "FAIL"} ({out})')
    return ok and bool(smoke)


def copy_assets(game, out):
    """The game's assets in `out` as a copy, where a build placed them as a link: an export
    is copied elsewhere whole."""
    assets = out / 'assets'
    if assets.is_symlink():
        assets.unlink()
        shutil.copytree(game.assets, assets) if game.assets.is_dir() else assets.mkdir()


def cmd_export(args):
    game = games.find()
    out = Path(args.out).resolve() if args.out else game.root / 'export'
    autopilot = autopilot_file(game, args.autopilot)
    return 0 if export_web_js(game, out / 'web', autopilot, keep_autopilot=args.keep_autopilot) else 1


# ---- the commands ----------------------------------------------------------------------

def parser():
    ap = argparse.ArgumentParser(prog='wgf', description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='command', required=True, metavar='COMMAND')
    p = sub.add_parser('new', help='a game, from libwgf\'s template for its language')
    p.add_argument('dir')
    p.add_argument('--name', help='its name (default: the directory\'s)')
    p.add_argument('--lang', choices=LANGS, default='js', help='its language (default: js)')
    p.set_defaults(run=cmd_new)
    p = sub.add_parser('build', help='the game, into build/<target>/')
    for target in games.TARGETS:
        p.add_argument(f'--{target}', action='store_true', help=f'for {target}')
    p.add_argument('--release', action='store_true')
    p.set_defaults(run=cmd_build)
    p = sub.add_parser('run', help='the game headless under node')
    p.add_argument('--frames', type=int, help='end after this many frames')
    p.add_argument('--autopilot', help='an autopilot file to fly it (app\'s format)')
    p.add_argument('--query', help='the page\'s query to run with, as a page has it ("enemies=200&seed=1"): '
                   'what App.getOption reads, and location.search')
    p.add_argument('--no-build', action='store_true')
    p.set_defaults(run=cmd_run)
    p = sub.add_parser('autopilot', help='the game flown by an autopilot file: PASS or FAIL')
    p.add_argument('file', help='the autopilot to fly')
    p.add_argument('--web', action='store_true', help='in a headless browser (default: headless)')
    p.add_argument('--query', help='the page\'s query to run with, as a page has it ("enemies=200&seed=1"): '
                   'what App.getOption reads, and location.search')
    p.add_argument('--size', type=window_size, metavar='WxH',
                   help='with --web: the browser\'s window (default 1024x900): a browser drawing on the CPU draws a smaller one '
                        'faster (512x288 about twice)')
    p.add_argument('--screenshots',
                   help='with --web: the folder its named screenshots go in (default build/screenshots)')
    p.add_argument('--timeout', type=float,
                   help='seconds the run may take (default: in a browser, two minutes and the file\'s last frame at '
                        '3 a second; headless, 600)')
    p.add_argument('--no-build', action='store_true')
    p.set_defaults(run=cmd_autopilot)
    p = sub.add_parser('screenshot', help='the web build at a frame, as a PNG')
    p.add_argument('--size', type=window_size, metavar='WxH',
                   help='the browser\'s window (default 1024x900): a browser drawing on the CPU draws a smaller one '
                        'faster (512x288 about twice)')
    p.add_argument('--frame', type=int, help='the frame (default: the autopilot\'s end, or 60)')
    p.add_argument('--autopilot', help='an autopilot file to fly it there first')
    p.add_argument('--query', help='the page\'s query to run with, as a page has it ("enemies=200&seed=1"): '
                   'what App.getOption reads, and location.search')
    p.add_argument('--out')
    p.add_argument('--timeout', type=float,
                   help='seconds the page may take to reach the frame (default: two minutes and the frame at 3 a '
                        'second)')
    p.add_argument('--no-build', action='store_true')
    p.set_defaults(run=cmd_screenshot)
    p = sub.add_parser('dump', help='the ecs\'s world at a frame, as a scene file\'s text')
    p.add_argument('--frame', type=int, help='the frame (default: the autopilot\'s end, or 60)')
    p.add_argument('--autopilot', help='an autopilot file to fly it there first')
    p.add_argument('--query', help='the page\'s query to run with, as a page has it ("enemies=200&seed=1"): '
                   'what App.getOption reads, and location.search')
    p.add_argument('--no-build', action='store_true')
    p.set_defaults(run=cmd_dump)
    p = sub.add_parser('inspect', help='the actors a selector matches at a frame, their components\' values')
    p.add_argument('selector', help='an actor\'s path (world/player), a pattern (goblin*), @<behavior>, or *')
    p.add_argument('--frame', type=int, help='the frame (default 60)')
    p.add_argument('--limit', type=int, default=20, help='the most actors shown (default 20)')
    p.add_argument('--autopilot', help='an autopilot file to fly it there')
    p.add_argument('--query', help='the page\'s query to run with, as a page has it ("enemies=200&seed=1"): '
                   'what App.getOption reads, and location.search')
    p.add_argument('--no-build', action='store_true')
    p.set_defaults(run=cmd_inspect)
    p = sub.add_parser('watch', help='values of the actors a selector matches over frames, summed up')
    p.add_argument('selector', help='an actor\'s path (world/player), a pattern (goblin*), @<behavior>, or *')
    p.add_argument('keys', nargs='+', help='<component>.<field>[.x|.y|.z|.w|.<n>] (transform.position.x), count, '
                   'up[.x|.y|.z], tilt, speed, probe.<name>, or js:<expression> (a JS game\'s globals)')
    p.add_argument('--from', dest='start', type=int, default=0, help='the first frame (default 0)')
    p.add_argument('--frames', type=int, default=120, help='how many frames from it (default 120)')
    p.add_argument('--every', type=int, default=1, help='one frame of every N sampled (default 1)')
    p.add_argument('--until', help='"<key> <op> <value>": the first frame it holds for a matched actor, with '
                   'that actor\'s values')
    p.add_argument('--around', help='"<key> <op> <value>": the range scanned (--every) for the first frame it holds, '
                   'then sampled every frame around it (--window), and that summed up')
    p.add_argument('--window', type=window_pair, default=(30, 60), metavar='BEFORE,AFTER',
                   help='with --around: frames before and after it (default 30,60)')
    p.add_argument('--rows', type=int, default=10, help='frames shown as a table (default 10; 0 for none)')
    p.add_argument('--autopilot', help='an autopilot file to fly it meanwhile')
    p.add_argument('--query', help='the page\'s query to run with, as a page has it ("enemies=200&seed=1"): '
                   'what App.getOption reads, and location.search')
    p.add_argument('--no-build', action='store_true')
    p.set_defaults(run=cmd_watch)
    p = sub.add_parser('serve', help='in a browser, rebuilt as a module, a shader, or an asset is saved')
    p.add_argument('--port', type=int, default=8080)
    p.add_argument('--no-reload', action='store_true', help='rebuild only: the page is left as it is')
    p.set_defaults(run=cmd_serve)
    p = sub.add_parser('export', help='export/web, smoke-tested')
    p.add_argument('--web', action='store_true', help='the web export (the only one: a game is JS)')
    p.add_argument('--autopilot', help='an autopilot to fly against each export in place of its smoke run '
                   '(its playthrough, say)')
    p.add_argument('--keep-autopilot', action='store_true',
                   help='retain the autopilot\'s runner in what is exported, so the page can be flown')
    p.add_argument('--out')
    p.set_defaults(run=cmd_export)
    return ap


def main(argv=None):
    args = parser().parse_args(argv)
    try:
        return args.run(args)
    except games.GameError as e:
        print(f'wgf: {e}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
