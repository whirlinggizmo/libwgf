"""`wgf serve`: the game in a browser, rebuilt as a module, a shader, or an asset is saved,
for the wgf tool (tools/wgf/cli.py). What the page then does is the mode's:

  reload   (the default) the page loads again: the game starts over with the new build
  none     (--no-reload) the page doesn't load again: the new build is there for when it is

The first build is on the variant's staged web host and JS binding; a rebuild copies the
game's modules again, as they are. A failed one is reported here, and the page retains what
it has.

A page that loads again is told to by a script this adds to the served page (not the
game's own web/index.html), which polls /__wgf_reload?since=<n> (a long poll).

The game's shaders/*.glsl are watched as well: one saved is packed again by libwgf's staged
wgf-pack-shader (dist/bin/<os>-<cpu>/, with sokol-shdc beside it: tools/stage_variant.py of a
native variant, and tools/setup_shdc.py) into assets/shaders/<name>.wgfshader, which is then an asset saved; one that doesn't compile
reports why here, and the packed file stays as it was. Standard library only.
"""
import json
import shutil
import signal
import subprocess
import sys
import threading
import time
import urllib.parse
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import examples  # noqa: E402
import game as games  # noqa: E402
import server  # noqa: E402

POLL_SECONDS = 20  # a long poll's longest wait: then the page polls again
MODES = ('reload', 'none')
RELOAD_SCRIPT = ('<script>(function ask(n){fetch("/__wgf_reload?since="+n,{cache:"no-store"}).then(function(r){'
                 'return r.json()}).then(function(a){if(n>=0&&a.version>n)location.reload();else ask(a.version)},'
                 'function(){setTimeout(function(){ask(n)},1000)})})(-1)</script>')
CHECK_SECONDS = 0.1


class Builds:
    """The builds so far: the latest's number, waited on by the page's long polls."""

    def __init__(self):
        self.version = 0
        self.changed = threading.Condition()

    def bump(self):
        with self.changed:
            self.version += 1
            self.changed.notify_all()
            return self.version

    def wait_newer(self, since, timeout):
        with self.changed:
            self.changed.wait_for(lambda: self.version > since, timeout)
            return self.version


def sources(directory, pattern='*.js'):
    """Each .js (or each file `pattern` matches) under `directory`, and a stamp of it: its
    time and size."""
    out = {}
    if not Path(directory).is_dir():
        return out
    for path in Path(directory).rglob(pattern):
        if not path.is_file():
            continue
        try:
            stat = path.stat()
        except OSError:
            continue
        out[str(path)] = (stat.st_mtime_ns, stat.st_size)
    return out


class Server:
    def __init__(self, game, port, mode='reload', echo=lambda text: print(text, flush=True)):
        self.game = game
        self.port = port
        self.mode = mode
        self.echo = echo
        self.out = game.build_dir('web')
        self.reloads = Builds()  # the times the page was told to load again

    def first_build(self):
        """The page, the host and the binding, the modules, and the assets; the served page
        given the script that loads it again, unless it never is."""
        games.build_web(self.game, out=self.out)
        if self.mode != 'none':
            page = self.out / 'index.html'
            text = page.read_text(encoding='utf-8')
            at = text.rfind('</body>')
            page.write_text(text[:at] + RELOAD_SCRIPT + '\n' + text[at:] if at >= 0 else text + RELOAD_SCRIPT,
                            encoding='utf-8')

    def rebuild(self, changed):
        names = ', '.join(Path(p).name for p in changed)
        self.echo(f'wgf serve: building ({names} changed)')
        started = time.monotonic()
        try:  # its modules, copied again as they are
            games.place_modules(self.game, self.out)
        except games.GameError as e:
            self.echo(str(e))
            self.echo('wgf serve: the build failed; the page retains what it has')
            return False
        took = round((time.monotonic() - started) * 1000)
        if self.mode == 'reload':
            self.reloads.bump()
            self.echo(f'wgf serve: built in {took} ms; the page loads again')
        else:
            self.echo(f'wgf serve: built in {took} ms; load the page again for it')
        return True
    def shaders_saved(self, changed):
        """Shader sources saved: each packed again into the assets, where the assets' watch
        finds it; one that doesn't compile reported, its packed file left; one gone, left too."""
        for path in changed:
            source = Path(path)
            if not source.is_file():
                continue
            packed = self.game.assets / 'shaders' / (source.stem + '.wgfshader')
            packed.parent.mkdir(parents=True, exist_ok=True)
            try:
                packer = examples.pack_shader()
            except RuntimeError as e:
                self.echo(f'wgf serve: {source.name} didn\'t pack: no wgf-pack-shader ({e})')
                continue
            done = subprocess.run([str(packer), str(source), '-o', str(packed)],
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
            if done.returncode != 0:
                self.echo(done.stdout.strip())
                self.echo(f'wgf serve: {source.name} didn\'t pack; the page retains the shader it has')
            else:
                self.echo(f'wgf serve: {source.name} packed')

    def assets_saved(self, changed):
        """Asset files saved (or gone): copied first where the build has a copy of the
        assets rather than a link to them; then, by the mode, the page loads again."""
        served = self.out / 'assets'
        names = []
        for path in changed:
            name = Path(path).relative_to(self.game.assets).as_posix()
            names.append(name)
            if not served.is_symlink() and Path(path).is_file():
                (served / name).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(path, served / name)
        said = ', '.join(names)
        if self.mode == 'none':
            self.echo(f'wgf serve: {said} saved; load the page again for it')
        else:
            self.echo(f'wgf serve: {said} saved; the page loads again')
            self.reloads.bump()

    def handler(self):
        reloads = self.reloads

        class Handler(server.handler_class(self.out, assets=None)):
            def end_headers(self):
                self.send_header('Cache-Control', 'no-store')  # a reload's files are new each build
                super().end_headers()

            def do_GET(self):
                parts = urllib.parse.urlsplit(self.path)
                if parts.path != '/__wgf_reload':
                    return super().do_GET()
                try:
                    since = int(urllib.parse.parse_qs(parts.query).get('since', ['0'])[0] or 0)
                except ValueError:
                    since = 0
                # a page without a number yet is told the latest at once
                version = reloads.version if since < 0 else reloads.wait_newer(since, POLL_SECONDS)
                body = json.dumps({'version': version}).encode()
                self.send_response(200)
                self.send_header('Content-Type', 'application/json')
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        return Handler

    def run(self, stop=None):
        """Build, serve, and rebuild on each save until `stop` is set (or forever). Ended by
        a terminate as by Ctrl-C."""
        if threading.current_thread() is threading.main_thread():
            def ended(_signal, _frame):
                raise KeyboardInterrupt
            signal.signal(signal.SIGTERM, ended)
        self.first_build()
        base, httpd = server.serve(self.out, port=self.port, handler=self.handler())
        does = {'reload': 'loads the page again', 'none': 'rebuilds it: load the page again for it'}[self.mode]
        self.echo(f'wgf serve: {self.game.name} at {base}/ (saving a module, a shader, or an asset {does}; '
                  f'Ctrl-C stops)')
        code = Watch(lambda: sources(self.game.source), self.rebuild)
        shaders = Watch(lambda: sources(self.game.root / 'shaders', '*.glsl'), self.shaders_saved)
        assets = Watch(lambda: sources(self.game.assets, '*'), self.assets_saved)
        try:
            while stop is None or not stop.is_set():
                time.sleep(CHECK_SECONDS)
                code.check()
                shaders.check()
                assets.check()
        except KeyboardInterrupt:
            pass
        finally:
            httpd.shutdown()
        return 0


class Watch:
    """Files watched by their stamps: once a change has settled (the files haven't moved since
    the last look, and aren't empty: an empty one is being saved), `then(changed)` is called with every
    path that moved or went."""

    def __init__(self, stamp, then):
        self.stamp, self.then = stamp, then
        self.stamps = stamp()
        self.changed, self.settling = [], False

    def check(self):
        current = self.stamp()
        moved = [p for p in current if self.stamps.get(p) != current[p]] + [p for p in self.stamps if p not in current]
        if moved:
            self.changed += [p for p in moved if p not in self.changed]
            self.stamps, self.settling = current, True
        elif self.settling and all(size > 0 for _, size in current.values()):
            self.settling = False
            changed, self.changed = self.changed, []
            self.then(changed)


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the wgf tool imports: there isn\'t anything to run '
                                   '(wgf serve serves).').parse_args()
    raise SystemExit('devserver.py: a module the wgf tool imports: there isn\'t anything to run (wgf serve serves)')
