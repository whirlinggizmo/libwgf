"""A game made with `wgf new`: its project file (wgf.json), and its builds and runs on each
target, for the wgf tool (tools/wgf/cli.py, devserver.py).

A game's directory:
  wgf.json        its name, title (its page's), language (lang: haxe, the default, or js),
                  main class (a JS program's: the module its page loads), where its sources, assets,
                  and autopilot are, its web size budget, gzipped (web_budget_kb), and
                  defines for every build of it (defines: names, or name=value, each a -D),
                  the optional parts its data needs (features: features.py's, as "gltf"
                  for a scene's model path=, "emitters" for its emitter lines),
                  and its playthrough (playthrough: the autopilot file, in its autopilot
                  folder, that libwgf's checks fly; playthrough.autopilot by default;
                  its frame times fly autopilot/bench.autopilot when it has one)
  src/ assets/ autopilot/
  web/index.html  its page: written once from libwgf's (hosts/web/page.html; a JS program's
                  from templates/js/) when it has none, never overwritten; the game's to change
  build/<target>/ what `wgf build` makes, for web, desktop, and headless: the program,
                  with its assets beside it, as `Asset.setHost("assets")` finds them
  export/         what `wgf export` makes: web/ (a static folder) and desktop/

A JS program runs in a page only: its modules are copied as they are beside the web host and
the JS binding (whole, or trimmed to what they call for an export); it has no desktop or
headless build. libwgf is the one this tool is part of: a game names none. Standard library
only.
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
import binding  # noqa: E402
import browser  # noqa: E402
import examples  # noqa: E402
import features  # noqa: E402  (tools/wgf/'s own, beside this file)
import jsbinding  # noqa: E402
import server  # noqa: E402
import variants  # noqa: E402
import webhost  # noqa: E402

ROOT = TOOLS.parent
PAGE = ROOT / 'hosts' / 'web' / 'page.html'
JS_PAGE = ROOT / 'templates' / 'js' / 'web' / 'index.html'
LANGS = ('haxe', 'js')  # what wgf.json's lang may say: the languages this tool builds
TARGETS = ('web', 'desktop', 'headless')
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
        self.name = data.get('name', '')
        if not self.name or not self.name.replace('-', '').replace('_', '').isalnum():
            raise GameError(f'{path}: a name of letters, digits, - and _ is needed ("{self.name}")')
        self.title = data.get('title', self.name)
        self.lang = data.get('lang', 'haxe')
        if self.lang not in LANGS:
            raise GameError(f'{path}: "lang" is one of {", ".join(LANGS)} ("{self.lang}")')
        self.main = data.get('main', 'main.js' if self.lang == 'js' else 'Main')
        self.source = self.root / data.get('source', 'src')
        self.assets = self.root / data.get('assets', 'assets')
        self.autopilot = self.root / data.get('autopilot', 'autopilot')
        self.budget_kb = data.get('web_budget_kb')
        self.playthrough = self.autopilot / data.get('playthrough', 'playthrough.autopilot')
        self.defines = data.get('defines', [])
        self.features = data.get('features', [])
        wrong = features.check(self.features, path)
        if wrong:
            raise GameError(wrong)
        if not isinstance(self.defines, list) or not all(isinstance(d, str) and d for d in self.defines):
            raise GameError(f'{path}: "defines" is a list of names (or name=value), each given to Haxe as -D')

    def build_dir(self, target):
        return self.root / 'build' / target


def port(folder):
    """The program a game's folder ships: its JS port (`<game>/js`, a wgf.json of its own) when it
    has one, else the folder. Pages, the frame times, and the size table take a game's this way."""
    folder = Path(folder)
    return folder / 'js' if (folder / 'js' / 'wgf.json').exists() else folder


def find(start=None):
    """The game whose wgf.json is in `start` (the working directory) or above it."""
    here = Path(start or os.getcwd()).resolve()
    for directory in (here, *here.parents):
        if (directory / 'wgf.json').exists():
            return Game(directory)
    raise GameError(f'no wgf.json in {here} or above: run this in a game made by `wgf new`')


def variant_for(target, release=False):
    if target == 'web':
        return variants.web(debug=not release)
    if target == 'headless':
        return variants.native('debug-headless')
    return variants.native('release' if release else 'debug')


def place_assets(game, beside):
    """The game's assets at `beside`/assets: a link to them where the system makes one,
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


def haxe(game, target_args, defines=(), extra=(), env=None):
    """Build the game with Haxe; (ok, its output). `env` is the environment it runs in:
    hxcpp's pinned one when not given, which a build with a haxelib of the machine's own (a
    hot one's hotreload-hx) can't use."""
    if binding.haxe() is None:
        raise GameError('no haxe on PATH: install Haxe 4.3.7 (BUILDING.md)')
    command = [binding.haxe(), '-cp', binding.SOURCE.parent, '-cp', game.source, *binding.MACROS, '--main', game.main,
               *target_args, *extra]
    for define in [*defines, *game.defines]:  # the build's, then the game's own (wgf.json)
        command += ['-D', define]
    done = subprocess.run([str(c) for c in command], cwd=game.root,
                          env=binding.hxcpp.env() if env is None else env, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, errors='replace')  # hxcpp, pinned
    return done.returncode == 0, done.stdout


def page(game):
    """The game's page, web/index.html: written once from libwgf's when it has none."""
    path = game.root / 'web' / 'index.html'
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        if game.lang == 'js':
            path.write_text(JS_PAGE.read_text(encoding='utf-8').replace('@NAME@', game.name), encoding='utf-8')
        else:
            path.write_text(PAGE.read_text(encoding='utf-8').replace('@WGF_PROGRAM@', game.name), encoding='utf-8')
    return path


def titled(text, title):
    """A page's text with its <title>'s text made `title` (wgf.json's), escaped; as it
    was when it has no <title>."""
    start = text.find('<title>')
    end = text.find('</title>', start)
    if start < 0 or end < 0:
        return text
    escaped = title.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')
    return text[:start + len('<title>')] + escaped + text[end:]


HOT_LIBRARY = 'hotreload-hx'
HOT_INSTALL = 'haxelib git hotreload-hx https://github.com/whirlinggizmo/hotreload-hx.git'


def hot_args():
    """A hot build's additions (wgf serve --hot): hotreload-hx, the machine's haxelib, whose
    own extraParams.hxml starts its macro."""
    return ['-lib', HOT_LIBRARY]


def has_hot():
    """Whether the machine's haxelib has hotreload-hx."""
    haxelib = shutil.which('haxelib')
    if haxelib is None:
        return False
    try:
        return subprocess.run([haxelib, 'path', HOT_LIBRARY], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                              timeout=60).returncode == 0
    except (OSError, subprocess.SubprocessError):
        return False


def js_modules(game):
    """A JS program's modules: each .js under its source folder, as a path from it."""
    if not game.source.is_dir():
        raise GameError(f'no source folder {game.source} (wgf.json\'s "source")')
    return sorted(p.relative_to(game.source) for p in game.source.rglob('*.js') if p.is_file())


def place_modules(game, out):
    """A JS program's modules copied into `out`, each where it is under its source folder, so
    their imports (./wgf-typed.js, ./other.js) find each other and the binding."""
    modules = js_modules(game)
    if Path(game.main) not in modules:
        raise GameError(f'no {game.main} in {game.source} (wgf.json\'s "main": the module its page loads)')
    for module in modules:
        (out / module).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(game.source / module, out / module)
    return modules


def js_trim(game, out, names=()):
    """What a JS program's modules call, written as a trimmed host's list in `out`: the raw
    binding's calls and the typed layer's members its text names, the Behavior class's calls
    when it extends it, and each feature's in `names`. (The listing, the constants it names,
    the typed members, whether it has behaviors.)"""
    text = ''.join((game.source / m).read_text(encoding='utf-8') for m in js_modules(game))
    calls, constants = jsbinding.names_in(text)
    typed_used, typed_calls = jsbinding.typed_names_in(
        text, (jsbinding.BINDING / f'{jsbinding.TYPED}.js').read_text(encoding='utf-8'))
    behaviors = jsbinding.behavior_calls(text)
    known = set(json.loads(webhost.FULL.read_text(encoding='utf-8'))['exports'])
    exports = ({'_' + c for c in calls | typed_calls | behaviors} | features.exports(names)) & known
    out.write_text(json.dumps({'exports': sorted(exports)}, indent=1) + '\n', encoding='utf-8')
    return out, constants, typed_used, bool(behaviors)


def build_web(game, release=False, hot=False, out=None, exports=None):
    """The game for the web in `out` (build/web): its page, the host (the full one, or a
    trimmed one from `exports`), the program, and its assets beside them. The directory.
    A JS program's `exports` are js_trim's names (a list of features), its host and binding
    trimmed to what its modules call; its modules are copied, not compiled."""
    out = Path(out) if out else game.build_dir('web')
    out.mkdir(parents=True, exist_ok=True)
    if game.lang == 'js':
        if hot:
            raise GameError('--hot is Haxe\'s (hotreload-hx): a JS program\'s page loads again on a save')
        try:
            if exports is None:
                webhost.build(variant_for('web', release), None, out)
            else:
                listing, constants, typed_used, behaviors = js_trim(game, out / 'exports.json', exports)
                webhost.build(variant_for('web', release), listing, out, constants=constants, typed_used=typed_used,
                              behaviors=behaviors)
                listing.unlink()
        except RuntimeError as e:
            raise GameError(str(e))
        (out / 'index.html').write_text(titled(page(game).read_text(encoding='utf-8'), game.title), encoding='utf-8')
        place_modules(game, out)
        place_assets(game, out)
        return out
    try:
        webhost.build(variant_for('web', release), exports, out, constants=False)  # Haxe has its own enums
    except RuntimeError as e:
        raise GameError(str(e))
    (out / 'index.html').write_text(titled(page(game).read_text(encoding='utf-8'), game.title), encoding='utf-8')
    defines = ['js-es=6'] + (['analyzer-optimize'] if release else []) + (['hotreload'] if hot else [])
    extra = (['-dce', 'full'] if release else []) + (hot_args() if hot else [])
    ok, output = haxe(game, ['--js', out / f'{game.name}.js'], defines, extra, env=dict(os.environ) if hot else None)
    if not ok:
        raise GameError(f'the build failed:\n{output.strip()}')
    place_assets(game, out)
    return out


def no_native(game):
    """Refuses a native build of a JS program: it runs in a page, or headless under node."""
    if game.lang == 'js':
        raise GameError('a JS program has no desktop build: it runs in a page (--web), or headless under node '
                        '(--headless)')


def build_js_headless(game, out=None):
    """A JS program built to run headless under node (`build/headless`): its modules and assets
    beside the headless web host (its null adapters: no window, GPU, or audio device), which
    node_host.mjs wraps as the program's wgf-host.js. The directory."""
    out = Path(out) if out else game.build_dir('headless')
    out.mkdir(parents=True, exist_ok=True)
    try:
        webhost.build(variants.web(headless=True), None, out)
    except RuntimeError as e:
        raise GameError(str(e))
    shutil.move(out / 'wgf-host.js', out / 'wgf-host-headless.js')
    shutil.copyfile(TOOLS / 'wgf' / 'node_host.mjs', out / 'wgf-host.js')
    place_modules(game, out)
    place_assets(game, out)
    return out


def run_js_node(out, game, autopilot=None, timeout=600, echo=True):
    """A JS program's headless build in `out`, run under node, flown by `autopilot` (its text) if
    given: (exit code, what it printed)."""
    node = shutil.which('node')
    if node is None:
        raise GameError('no node on PATH: a JS program runs headless under node')
    with tempfile.TemporaryDirectory() as scratch:
        command = [node, str(TOOLS / 'wgf' / 'node_run.mjs'), str(out), game.main]
        if autopilot is not None:
            path = Path(scratch) / 'run.autopilot'
            path.write_text(autopilot, encoding='utf-8')
            command.append(str(path))
        done = subprocess.run(command, cwd=out, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                              errors='replace', timeout=timeout)
    if echo:
        print(done.stdout, end='')
    return done.returncode, done.stdout


def build_native(game, target, release=False, out=None, record=False, autopilot=True):
    """The game built by hxcpp against libwgf's staged variant for `target` (desktop or
    headless), its executable in `out` (build/<target>) with its assets beside it; with
    `record`, built to record a run by hand (-D wgf_record), in build/<target>-record, as
    no other build is; with `autopilot` (every build but a shipped one), able to be flown and
    to load its assets again in place (-D wgf_autopilot, the runner linked; -D wgf_reload).
    The executable's path."""
    no_native(game)
    variant = variant_for(target, release)
    if not binding.has_hxcpp():
        raise GameError(f'no hxcpp: {binding.hxcpp.ensure()}')
    try:
        examples.prepare(variant)
    except RuntimeError as e:
        raise GameError(str(e))
    built_in = game.build_dir(target + ('-record' if record else ''))
    out = Path(out) if out else built_in
    work = built_in / 'cpp'
    defines = ['HXCPP_M64', f'wgf_out={variants.out(variant).as_posix()}',
               f'wgf_binding={binding.BINDING.as_posix()}'] + (['wgf_headless'] if target == 'headless' else [])
    defines += ['wgf_record'] if record else []
    built_with = ['autopilot', 'reload'] if autopilot else []  # the build's, beside wgf.json's
    defines += features.defines(game.features + built_with)
    ok, output = haxe(game, ['--cpp', work], defines, [] if release else ['-debug'])
    if not ok:
        raise GameError(f'the build failed:\n{output.strip()}')
    suffix = '.exe' if os.name == 'nt' else ''
    built = work / (f'{game.main}{"-debug" if not release else ""}{suffix}')
    if not built.exists():
        built = work / f'{game.main}{suffix}'
    out.mkdir(parents=True, exist_ok=True)
    exe = out / f'{game.name}{suffix}'
    shutil.copy2(built, exe)
    place_assets(game, out)
    return exe


def frames_autopilot(frames):
    """An autopilot that runs `frames` frames, then ends."""
    return f'wgf-autopilot 1\nat {max(frames - 1, 0)} end\n'


def run_native(exe, autopilot=None, timeout=600, echo=True, record=None):
    """Run a native build, with `autopilot` (its text) flying it, or with `record` (a path)
    recording what it is given there; (exit code, its output). Its output is echoed as
    it comes."""
    env = dict(os.environ)
    if record is not None:
        env['LIBWGF_AUTOPILOT_RECORD'] = str(record)
    scratch = None
    if autopilot is not None:  # in a scratch folder, never beside the program (an export ships that folder)
        scratch = tempfile.TemporaryDirectory(prefix='wgf-run-')
        path = Path(scratch.name) / 'run.autopilot'
        path.write_text(autopilot, encoding='utf-8')
        env['LIBWGF_AUTOPILOT'] = str(path)
    lines = []
    with subprocess.Popen([str(exe)], cwd=exe.parent, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True, errors='replace') as process:
        killed = threading.Event()
        timer = threading.Timer(timeout, lambda: (killed.set(), process.kill()))
        timer.start()
        for line in process.stdout:
            lines.append(line.rstrip('\n'))
            if echo:
                print(line, end='', flush=True)
        timer.cancel()
    if killed.is_set():
        lines.append(f'[ERROR] wgf: nothing ended the run within {timeout:g} s')
    if scratch is not None:
        scratch.cleanup()
    return process.returncode, '\n'.join(lines)


def run_page(site, page_path, autopilot=None, until=AUTOPILOT_ENDED, timeout=120, on_line=None,
             browser_path=None, echo=True, screenshot=None, screenshots=None):
    """`site` served as it is (a game's assets are beside its page), and its page at
    `page_path` run as run_page_url runs one. The lines logged."""
    base, httpd = server.serve(site, assets=None)
    try:
        return run_page_url(f'{base}/{page_path}', autopilot, until, timeout, on_line, browser_path, echo, screenshot,
                            screenshots)
    finally:
        httpd.shutdown()


def run_page_url(url, autopilot=None, until=AUTOPILOT_ENDED, timeout=120, on_line=None,
                 browser_path=None, echo=True, screenshot=None, screenshots=None):
    """Load `url` in a headless browser, handing the page `autopilot` to fly it,
    until a console line contains one of `until`, or `on_line(line)`, which sees each line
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
        debug_base, session = browser.launch_browser(processes, browser_path, 'headless')
        session.close()
        page_target = browser.page_target(debug_base)
        session = browser.open_session(page_target['webSocketDebuggerUrl'])
        session.on_event(on_event)
        session.send('Runtime.enable')
        session.send('Page.enable')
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
    """What a failed run said of why: its error and FAIL lines, or that it said nothing
    of a verdict."""
    lines = output if isinstance(output, list) else output.splitlines()
    said = [line for line in lines if '[ERROR]' in line or '[FATAL]' in line or AUTOPILOT_FAIL in line]
    return said or ['the run ended with no PASS or FAIL from its autopilot']


def judged(output):
    """An autopilot run's verdict from what it logged: True for PASS with no error, False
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
                            epilog='A module the wgf tool imports: there is nothing to run.').parse_args()
    raise SystemExit('game.py: a module the wgf tool imports: there is nothing to run')
