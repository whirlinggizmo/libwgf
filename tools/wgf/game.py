"""A game created with `wgf new`: its project file (wgf.json), and its builds and runs, for the
wgf tool (tools/wgf/cli.py, devserver.py).

A game's directory:
  wgf.json        its name, title (its page's), language (lang: js), main module (the one
                  its page loads), where its sources, assets, and autopilot are, its web
                  size budget, gzipped (web_budget_kb), and its playthrough (playthrough: the autopilot
                  file, in its autopilot folder, that libwgf's checks fly;
                  playthrough.autopilot by default; its frame times fly
                  autopilot/bench.autopilot when it has one); a key other than these
                  is refused, so a misspelt one isn't read as absent
  src/ assets/ autopilot/
  web/index.html  its page: written once from templates/js/ when it doesn't have one, never
                  overwritten; the game's to change
  build/<target>/ what `wgf build` produces, for web and headless: the application, with its
                  assets beside it, as `Asset.setHost("assets")` finds them
  export/         what `wgf export` produces: web/ (a static folder)

A JS application runs in a page, or headless under node on the headless web host: its modules
are copied as they are beside the web host and the JS binding (the variant's staged ones,
or a host and binding trimmed to what they call, for an export). It doesn't have a desktop build.
libwgf is the one this tool is part of: a game doesn't name one. A game is built against the
variants staged in its dist/, as a release has them: the tool never builds or stages libwgf, so
in a checkout a change to libwgf reaches a game once its variant is staged again
(tools/stage_variant.py <variant>; examples.prepare_games stages all three). Standard library only.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))  # an embedded Python (Windows) doesn't add it
import browser  # noqa: E402
import jsbinding  # noqa: E402
import server  # noqa: E402
import variants  # noqa: E402
import webhost  # noqa: E402

ROOT = TOOLS.parent
JS_PAGE = ROOT / 'templates' / 'js' / 'web' / 'index.html'
LANGS = ('js',)  # what wgf.json's lang may specify: the languages this tool builds
# wgf.json's keys: one that isn't among them is refused
KEYS = ('name', 'title', 'lang', 'main', 'source', 'assets', 'autopilot', 'web_budget_kb', 'playthrough')
TARGETS = ('web', 'headless')
AUTOPILOT_PASS = 'wgf_autopilot: PASS'
AUTOPILOT_FAIL = 'wgf_autopilot: FAIL'
# The run's result, its last line: "PASS (" or "FAIL (", never a failed expectation's
# "FAIL at frame ...", after which the run goes on (to its screenshots, say)
AUTOPILOT_ENDED = ('wgf_autopilot: PASS (', 'wgf_autopilot: FAIL (')


class GameError(RuntimeError):
    pass


class Game:
    """A game's project: wgf.json read, its paths made absolute."""

    def __init__(self, root):
        self.root = Path(root).resolve()
        path = self.root / 'wgf.json'
        try:
            data = json.loads(path.read_text(encoding='utf-8'))
        except (OSError, ValueError) as e:
            raise GameError(f'{path}: {e}')
        if not isinstance(data, dict):
            raise GameError(f'{path}: an object of keys is required')
        unknown = sorted(key for key in data if key not in KEYS)
        if unknown:
            raise GameError(f'{path}: "{unknown[0]}" isn\'t a key of wgf.json (its keys: {", ".join(KEYS)})')
        self.name = data.get('name', '')
        if not self.name or not self.name.replace('-', '').replace('_', '').isalnum():
            raise GameError(f'{path}: a name of letters, digits, - and _ is required ("{self.name}")')
        self.title = data.get('title', self.name)
        self.lang = data.get('lang', 'js')
        if self.lang not in LANGS:
            raise GameError(f'{path}: "lang" is one of {", ".join(LANGS)} ("{self.lang}")')
        self.main = data.get('main', 'main.js')
        self.source = self.root / data.get('source', 'src')
        self.assets = self.root / data.get('assets', 'assets')
        self.autopilot = self.root / data.get('autopilot', 'autopilot')
        self.budget_kb = data.get('web_budget_kb')
        self.playthrough = self.autopilot / data.get('playthrough', 'playthrough.autopilot')

    def build_dir(self, target):
        return self.root / 'build' / target


def find(start=None):
    """The game whose wgf.json is in `start` (the working directory) or above it."""
    here = Path(start or os.getcwd()).resolve()
    for directory in (here, *here.parents):
        if (directory / 'wgf.json').exists():
            return Game(directory)
    raise GameError(f'no wgf.json in {here} or above: run this in a game created by `wgf new`')


def variant_for(target, release=False):
    return variants.web(debug=not release, headless=target == 'headless')


def place_assets(game, beside):
    """The game's assets at `beside`/assets: a link to them where the system can create one,
    else a copy."""
    dest = beside / 'assets'
    if dest.is_symlink() or dest.is_file():
        dest.unlink()
    elif dest.is_dir():
        shutil.rmtree(dest)
    if not game.assets.is_dir():
        dest.mkdir(parents=True)
        return dest
    try:
        os.symlink(game.assets, dest, target_is_directory=True)
    except OSError:
        shutil.copytree(game.assets, dest)
    return dest


def page(game):
    """The game's page, web/index.html: written once from libwgf's when it doesn't have one."""
    path = game.root / 'web' / 'index.html'
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(JS_PAGE.read_text(encoding='utf-8').replace('@NAME@', game.name), encoding='utf-8')
    return path


def titled(text, title):
    """A page's text with its <title>'s text made `title` (wgf.json's), escaped; as it
    was when it doesn't have a <title>."""
    start = text.find('<title>')
    end = text.find('</title>', start)
    if start < 0 or end < 0:
        return text
    escaped = title.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')
    return text[:start + len('<title>')] + escaped + text[end:]


def js_modules(game):
    """A JS application's modules: each .js under its source folder, as a path from it."""
    if not game.source.is_dir():
        raise GameError(f'no source folder {game.source} (wgf.json\'s "source")')
    return sorted(p.relative_to(game.source) for p in game.source.rglob('*.js') if p.is_file())


def place_modules(game, out):
    """A JS application's modules copied into `out`, each where it is under its source folder, so
    their imports (./wgf-typed.js, ./other.js) find each other and the binding."""
    modules = js_modules(game)
    if Path(game.main) not in modules:
        raise GameError(f'no {game.main} in {game.source} (wgf.json\'s "main": the module its page loads)')
    for module in modules:
        (out / module).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(game.source / module, out / module)
    return modules


# The autopilot's runner is a build's, not a game's: no module names it, so its export is retained
# for a build that is flown (the binding calls it when it is there), and left out of what ships.
# An optional part a game uses is in its modules, as its enable (App.enableEmitters()).
AUTOPILOT = '_wgf_app_enable_autopilot'


def js_trim(game, out, autopilot=False):
    """What a JS application's modules call, written as a trimmed host's list in `out`: the raw
    binding's calls and the typed layer's members its text names, the Behavior class's calls
    when it extends it, and the autopilot's runner when `autopilot`. (The listing, the constants
    it names, the typed members, whether it has behaviors.)"""
    text = ''.join((game.source / m).read_text(encoding='utf-8') for m in js_modules(game))
    calls, constants = jsbinding.names_in(text)
    typed_used, typed_calls = jsbinding.typed_names_in(
        text, (jsbinding.BINDING / f'{jsbinding.TYPED}.js').read_text(encoding='utf-8'))
    behaviors = jsbinding.behavior_calls(text)
    known = set(json.loads(webhost.FULL.read_text(encoding='utf-8'))['exports'])
    exports = ({'_' + c for c in calls | typed_calls | behaviors} | ({AUTOPILOT} if autopilot else set())) & known
    out.write_text(json.dumps({'exports': sorted(exports)}, indent=1) + '\n', encoding='utf-8')
    return out, constants, typed_used, bool(behaviors)


def build_web(game, release=False, out=None, trimmed=False, autopilot=False):
    """The game for the web in `out` (build/web): its page, the host and the JS binding (the
    variant's staged ones, or trimmed to what its modules call when `trimmed`, with the
    autopilot's runner when `autopilot`: js_trim), its modules copied, and its assets beside
    them. The directory."""
    out = Path(out) if out else game.build_dir('web')
    out.mkdir(parents=True, exist_ok=True)
    try:
        if not trimmed:
            webhost.full(variant_for('web', release), out, stage=False)
        else:
            listing, constants, typed_used, behaviors = js_trim(game, out / 'exports.json', autopilot)
            webhost.build(variant_for('web', release), listing, out, stage=False, constants=constants,
                          typed_used=typed_used, behaviors=behaviors)
            listing.unlink()
    except RuntimeError as e:
        raise GameError(str(e))
    (out / 'index.html').write_text(titled(page(game).read_text(encoding='utf-8'), game.title), encoding='utf-8')
    place_modules(game, out)
    place_assets(game, out)
    return out


def build_js_headless(game, out=None):
    """A JS application built to run headless under node (`build/headless`): its modules and assets
    beside the headless web host (its null adapters: no window, GPU, or audio device), which
    node_host.mjs wraps as the application's wgf-host.js. The directory."""
    out = Path(out) if out else game.build_dir('headless')
    out.mkdir(parents=True, exist_ok=True)
    try:
        webhost.full(variants.web(headless=True), out, stage=False)
    except RuntimeError as e:
        raise GameError(str(e))
    shutil.move(out / 'wgf-host.js', out / 'wgf-host-headless.js')
    shutil.copyfile(TOOLS / 'wgf' / 'node_host.mjs', out / 'wgf-host.js')
    place_modules(game, out)
    place_assets(game, out)
    return out


def run_js_node(out, game, autopilot=None, timeout=600, echo=True, query=None, watch_js=None):
    """A JS application's headless build in `out`, run under node, flown by `autopilot` (its text) if
    given, with `query` its page's query if given ("enemies=200&seed=1": node_run.mjs's
    WGF_QUERY), and `watch_js`'s expressions evaluated at each dump (node_host.mjs's
    WGF_WATCH_JS): (exit code, what it printed)."""
    node = shutil.which('node')
    if node is None:
        raise GameError('no node on PATH: a JS application runs headless under node')
    with tempfile.TemporaryDirectory() as scratch:
        command = [node, str(TOOLS / 'wgf' / 'node_run.mjs'), str(out), game.main]
        if autopilot is not None:
            path = Path(scratch) / 'run.autopilot'
            path.write_text(autopilot, encoding='utf-8')
            command.append(str(path))
        env = dict(os.environ)
        if query:
            env['WGF_QUERY'] = query
        if watch_js:
            env['WGF_WATCH_JS'] = json.dumps(watch_js)
        done = subprocess.run(command, cwd=out, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                              errors='replace', timeout=timeout, env=env)
    if echo:
        print(done.stdout, end='')
    return done.returncode, done.stdout


def frames_autopilot(frames):
    """An autopilot that runs `frames` frames, then ends."""
    return f'wgf-autopilot 1\nat {max(frames - 1, 0)} end\n'


def run_page(site, page_path, autopilot=None, until=AUTOPILOT_ENDED, timeout=120, on_line=None,
             browser_path=None, echo=True, screenshot=None, screenshots=None, query=None, size=None):
    """`site` served as it is (a game's assets are beside its page), and its page at
    `page_path` run as run_page_url runs one, with `query` its query if given, and `size` the
    browser's window ((width, height); default the browser module's). The lines logged."""
    base, httpd = server.serve(site, assets=None)
    search = '?' + query.lstrip('?') if query else ''
    try:
        return run_page_url(f'{base}/{page_path}{search}', autopilot, until, timeout, on_line, browser_path, echo, screenshot,
                            screenshots, size)
    finally:
        httpd.shutdown()


def run_page_url(url, autopilot=None, until=AUTOPILOT_ENDED, timeout=120, on_line=None,
                 browser_path=None, echo=True, screenshot=None, screenshots=None, size=None):
    """Load `url` in a headless browser (its window `size`, (width, height), if given), handing the page `autopilot` to fly it,
    until a console line contains one of `until`, or `on_line(line)`, which receives each line
    first, returns true.
    With `screenshot` (a path), the page is saved there as a PNG when the autopilot logs its
    SCREENSHOT, and the run ends. With `screenshots` (a folder), every SCREENSHOT the
    autopilot logs is saved there as <name>.png as the run goes on, as near its frame as
    the browser's capture allows (the page runs on while it captures). The lines logged."""
    if screenshot is not None:
        until = tuple(until) + ('wgf_autopilot: SCREENSHOT',)
    browser_path = browser.find_browser(browser_path)
    processes = browser.RunProcesses('wgf')
    processes.install_handlers()
    lines, done = [], threading.Event()
    shots, shot_ready = [], threading.Event()  # names logged, for the main thread to capture

    def on_event(message):
        if message.get('method') == 'Runtime.consoleAPICalled':
            text = ' '.join(str(a.get('value', a.get('description', ''))) for a in message['params']['args'])
        elif message.get('method') == 'Runtime.exceptionThrown':
            details = message['params']['exceptionDetails']
            text = '[ERROR] exception: ' + str(details.get('exception', {}).get('description', details.get('text')))
        else:
            return
        lines.append(text)
        if echo:
            print(text, flush=True)
        if on_line is not None and on_line(text):
            done.set()
        if screenshots is not None and 'wgf_autopilot: SCREENSHOT ' in text:
            shots.append(text.split('wgf_autopilot: SCREENSHOT ', 1)[1].strip())
            shot_ready.set()
        if any(mark in text for mark in until) or text.startswith('[ERROR] exception'):
            done.set()

    try:
        window = {'window_size': f'{size[0]},{size[1]}'} if size else {}
        debug_base, session = browser.launch_browser(processes, browser_path, 'headless', **window)
        session.close()
        page_target = browser.page_target(debug_base)
        session = browser.open_session(page_target['webSocketDebuggerUrl'])
        session.on_event(on_event)
        session.send('Runtime.enable')
        session.send('Page.enable')
        if size:  # the page's viewport exactly: a window is no narrower than 500, the browser's least
            session.send('Emulation.setDeviceMetricsOverride',
                         {'width': size[0], 'height': size[1], 'deviceScaleFactor': 1, 'mobile': False})
        if autopilot is not None:
            session.send('Page.addScriptToEvaluateOnNewDocument',
                         {'source': f'globalThis.wgfAutopilot = {json.dumps(autopilot)};'})
        session.send('Page.navigate', {'url': url})
        ended = time.monotonic() + timeout
        while screenshots is not None and not done.is_set() and time.monotonic() < ended:
            if shot_ready.wait(0.05):
                shot_ready.clear()
                while shots:
                    save_shot(session, Path(screenshots), shots.pop(0))
        while shots:  # those logged with the end
            save_shot(session, Path(screenshots), shots.pop(0))
        if not done.wait(max(0.0, ended - time.monotonic())):
            lines.append(f'[ERROR] wgf: nothing ended the run within {timeout} s')
        elif screenshot is not None and any('wgf_autopilot: SCREENSHOT' in line for line in lines):
            import base64
            shot = session.send('Page.captureScreenshot', {'format': 'png'})
            Path(screenshot).write_bytes(base64.b64decode(shot['data']))
        session.close()
    finally:
        processes.stop()
    return lines


def save_shot(session, folder, name):
    """The page now, as <folder>/<name>.png: a name of letters, digits, "-", "_", ".".
    A name with anything else is saved with those replaced by "_"."""
    import base64
    safe = ''.join(c if c.isalnum() or c in '-_.' else '_' for c in name) or 'shot'
    folder.mkdir(parents=True, exist_ok=True)
    shot = session.send('Page.captureScreenshot', {'format': 'png'})
    (folder / f'{safe}.png').write_bytes(base64.b64decode(shot['data']))
    print(f'wgf: screenshot {name}: {folder / (safe + ".png")}', flush=True)


def autopilot_seconds(text):
    """How long a run of the autopilot `text` may take in a browser: two minutes, and
    its last frame's at 3 frames a second (a headless browser's software drawing
    can be that slow), with each wait's longest on top (30 s, or its own `within`)."""
    last, waits = 0, 0.0
    for line in text.splitlines():
        words = line.split('#', 1)[0].split()
        if len(words) >= 3 and words[0] == 'at' and words[1].isdigit():
            last = max(last, int(words[1]))
            if words[2] == 'wait':
                within = words.index('within') if 'within' in words else -1
                try:
                    waits += float(words[within + 1]) if 0 <= within < len(words) - 1 else 30
                except ValueError:
                    waits += 30
    return 120 + last / 3 + waits


def why_failed(output):
    """What a failed run reported of why: its error and FAIL lines, or that it didn't report anything
    of a verdict."""
    lines = output if isinstance(output, list) else output.splitlines()
    said = [line for line in lines if '[ERROR]' in line or '[FATAL]' in line or AUTOPILOT_FAIL in line]
    return said or ['the run ended without a PASS or FAIL from its autopilot']


def judged(output):
    """An autopilot run's verdict from what it logged: True for PASS without an error, False
    for FAIL or an error, None for no verdict."""
    lines = output if isinstance(output, list) else output.splitlines()
    errors = [line for line in lines if '[ERROR]' in line or '[FATAL]' in line]
    if any(AUTOPILOT_FAIL in line for line in lines) or errors:
        return False
    return True if any(AUTOPILOT_PASS in line for line in lines) else None


def dumped(output, part='ecs'):
    """What an autopilot's dump logged for `part`, as its text."""
    lines = output if isinstance(output, list) else output.splitlines()
    mark = f'wgf_autopilot: DUMP {part}| '
    return '\n'.join(line.split(mark, 1)[1] for line in lines if mark in line)


def gzip_size(path):
    import gzip
    return len(gzip.compress(Path(path).read_bytes(), 9))


def wait_for(predicate, timeout, step=0.1):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if predicate():
            return True
        time.sleep(step)
    return False


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the wgf tool imports: there isn\'t anything to run.').parse_args()
    raise SystemExit('game.py: a module the wgf tool imports: there isn\'t anything to run')
