#!/usr/bin/env python3
"""Run one entrant of helix's Wardens trial on libwgf: a fresh `claude -p` building the game
from helix's spec alone, in JS on libwgf's JS binding, under the conditions helix's entrants
had (../helix's docs/trials/README.md, "Running one"; its tools/run_entrant.py), so its
cost and its grade read beside theirs.

    tools/run_entrant.py <entrant directory> [--engine libwgf|c|pixi|three] [--libwgf <worktree>]
        [--helix <checkout>] [--model sonnet] [--hours 3] [--command CMD]

--engine names what the entrant builds with: libwgf (the default), or a JS engine in a page
to set beside it, PixiJS with PixiJS 3D (pixi) or three.js (three). Each has the same spec
and assets; a JS engine's entrant has its brief (pixi: games/wardens/trial/pixi/brief.md;
three: helix's templates/wardens/three/brief.md, unchanged), its package.json and lock
installed by `npm ci`, and helix's three.js run.cjs and index.html, which bundle the game
and run it in a headless Chromium (helix's Playwright, read-only). A pixi entrant's docs/
is PixiJS's docs for agents, mirrored from its llms.txt (https://pixijs.com/llms.txt, and
PixiJS 3D's under it): every page an index links, its links rewritten to the copies' (fetched once
into libwgf's user cache, trial-docs/). A three entrant has three.js's sources alone, as
helix's had.

A libwgf entrant's directory is created, and must not be there yet unless --command is given,
as a game `wgf new` creates (wgf.json, src/main.js, web/index.html: a JS application), with:
- brief.md: games/wardens/trial/js/brief.md, its {DIR} the directory, {NAME} the game's
  name, and {HOME} the staged libwgf, dist/ (shaders/wgf.glsl and bin/<os>-<cpu>/wgf-pack-shader,
  which wgf_shader.h names);
- spec.md and assets/: helix's docs/trials/templates/wardens/, unchanged (assets/CREDITS.md
  is helix's);
- docs/api/: the JS binding's API: bindings/js/README.md, and the declarations of the raw
  binding (wgf.d.ts) and its typed layer (wgf-typed.d.ts), generated from the headers, each
  call with its doc comment, with docs/BINDINGS.md: what helix's entrants had as raylib's
  headers;
- docs/examples/: libwgf's C examples, each example's .c and .h files, as helix's had
  raylib's;
- docs/llms.txt: an index of the two for agents, a line a type and an example
  (tools/llms.py's), as PixiJS's llms.txt is its docs'; a type's line links its own file,
  docs/api/types/<Type>.d.ts, cut from wgf-typed.d.ts at its `// type` line.
A directory inside a git repository is refused, as the entrant would read its commits.

--engine c is libwgf's too, in C (games/wardens/trial/c/brief.md): a small project of the
entrant's own (CMakeLists.txt and src/main.c), built in its directory against the
worktree's staged linux-x64-debug variant, with libwgf's headers (docs/include/), its C examples, and their
index (docs/llms.txt). They only read the worktree, so they share one.

--libwgf names the worktree of libwgf the entrant builds against, at the commit being
tried: a checkout of the entrant's own, so it doesn't change under it, its three web variants
built and staged in its dist/ (the headless one, the debug page's, and the release one:
`tools/check_games.py` stages them, or tools/stage_variant.py each). The wgf tool builds a
game against what is staged and never stages again, so dist/ is read-only to the entrant;
its build/ is writable. The worktree is marked with its entrant (.entrant) and refused to
another. Its games/ and docs/ are hidden, as they contain libwgf's own Wardens and its
history.

The entrant runs in a bubblewrap sandbox: an empty home with the Claude Code binary, the
toolchains (Emscripten, node), and libwgf's user cache (sokol-shdc) read-only, and only ~/.claude (its
session), the worktree's build/ and dist/, its directory, and its saves (.home/<name>
beside it) writable; ~/.claude.json copied in. /dev's devices, the user's /run sockets
(PulseAudio, D-Bus) and /tmp are hidden but for a private display's socket: Xvfb, drawn
by Mesa on the CPU, without sound (ALSA's default device null, no PulseAudio server). The
JSON result (usage, cost, turns, duration) goes to result.json, stderr to stderr.log, the
start and end to run.log.

A run is a trial build of this machine's queue, shared with the bindings' sessions (`quiet-turn
build --trial`, ~/.local/bin; --who names the run's session, libwgf by default): at most three run
at once, one a session, beside other builds, never during a quiet turn, so its wall-clock time isn't comparable
with a run made alone (Rob's choice, 2026-12-11). Where quiet-turn isn't installed, or the caller
holds the machine's turn already, it runs at once. An entrant stopped at its deadline leaves no
result of its own: result.json is then made from its session's transcript (~/.claude/projects),
its assistant messages and its tokens, without a cost or a count of turns. After every run its
transcript's totals also go to transcript.json, as claude's result.json can hold its last turn alone.
An entrant has only Bash, Read, Write, Edit, Glob, and Grep (--tools; Rob's, 2026-12-11): before,
those were only allowed, and others that ask nothing (Monitor, a task in the background, a to-do
list) could be used too.

--command runs a shell command in the entrant's environment in place of claude, to check
the harness, without waiting for a turn. Linux only (bubblewrap, Xvfb). Standard library only.
"""
import argparse
import os
import shutil
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from datetime import datetime
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import browser  # noqa: E402
import usercache  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
TRIAL = ROOT / 'games' / 'wardens' / 'trial'
BRIEF = TRIAL / 'js' / 'brief.md'  # the JS entrant's (TRIAL / 'brief.md' is a past trial's)
PIXI_DOCS = 'https://pixijs.com/llms.txt'
PLAYWRIGHT_BROWSERS = Path(os.environ.get('PLAYWRIGHT_BROWSERS_PATH', Path.home() / '.cache/ms-playwright'))
NAME = 'wardens'  # the game's name in wgf.json
HOME = Path('dist')  # the worktree's staged libwgf, its WGF_HOME
# what the wgf tool builds a JS game against: headless, the debug page's, and an export's
GAME_VARIANTS = ('wasm32-debug-headless', 'wasm32-debug', 'wasm32-release')
NATIVE_OUT = HOME / 'lib' / 'linux-x64' / 'debug'  # what a C entrant builds against
TOOLS = 'Bash,Read,Write,Edit,Glob,Grep'  # the only tools an entrant has (--tools), each allowed
FREE_GB = 20  # the disk an entrant's run requires free: its builds


def log(entrant, line):
    with open(entrant / 'run.log', 'a', encoding='utf-8') as f:
        f.write(datetime.now().astimezone().isoformat(timespec='seconds') + ' ' + line + '\n')


def links(text):
    """A Markdown text's link targets, in order."""
    out, at = [], 0
    while True:
        at = text.find('](', at)
        if at < 0:
            return out
        end = text.find(')', at)
        if end < 0:
            return out
        out.append(text[at + 2:end])
        at = end


def fetched(url, cache):
    """A page's text, from the cache, else fetched into it."""
    parts = urllib.parse.urlsplit(url)
    path = cache / parts.netloc / parts.path.lstrip('/')
    if not path.exists():
        request = urllib.request.Request(url, headers={'User-Agent': 'wgf-trial-docs'})
        for attempt in range(3):
            try:
                with urllib.request.urlopen(request, timeout=60) as response:
                    data = response.read()
                break
            except urllib.error.HTTPError:
                raise
            except OSError:
                if attempt == 2:
                    raise
                time.sleep(2)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        time.sleep(0.2)
    return path.read_text(encoding='utf-8')


def mirror_docs(index, out):
    """Docs for agents, from an llms.txt and every page it links (an llms.txt it links the
    same way), and every page in a page's folder that a page links, copied under `out` with
    their links rewritten to the copies': the first index is out/llms.txt, one under its folder
    (https://pixijs.com/3d/llms.txt) out/3d/llms.txt, and a page out/<host>/<path>. A link
    elsewhere stays as it was."""
    cache = usercache.cache_dir('trial-docs')
    root = urllib.parse.urlsplit(index)
    base = root.path.rsplit('/', 1)[0] + '/'

    def local(url):
        parts = urllib.parse.urlsplit(url)
        if parts.netloc == root.netloc and parts.path.startswith(base):
            return Path(parts.path[len(base):])
        return Path(parts.netloc) / parts.path.lstrip('/')

    pages, queue = {}, [index]
    while queue:
        url = queue.pop(0)
        if url in pages:
            continue
        try:
            pages[url] = fetched(url, cache)
        except OSError as e:  # a page a page links that isn't there: its link stays
            print(f'run_entrant: {url}: {e}', file=sys.stderr)
            continue
        folder = url.rsplit('/', 1)[0] + '/'
        for target in links(pages[url]):
            whole = urllib.parse.urljoin(url, target.split('#')[0])
            if url.endswith('llms.txt') and (whole.endswith('.md') or whole.endswith('llms.txt')):
                queue.append(whole)
            elif whole.endswith('.html') and whole.startswith(folder) and '/' not in whole[len(folder):]:
                queue.append(whole + '.md')  # a page's HTML: its Markdown beside it
            elif whole.endswith('.md') and whole.startswith(folder) and '/' not in whole[len(folder):]:
                queue.append(whole)
    for url, text in pages.items():
        here = local(url)
        for target in sorted(set(links(text)), key=len, reverse=True):
            whole, _, anchor = urllib.parse.urljoin(url, target).partition('#')
            if whole + '.md' in pages:  # a page's HTML, linked where its Markdown is here
                whole += '.md'
            if whole in pages:
                mine = os.path.relpath(local(whole), here.parent) + ('#' + anchor if anchor else '')
                text = text.replace('](' + target + ')', '](' + mine + ')')
        (out / here).parent.mkdir(parents=True, exist_ok=True)
        (out / here).write_text(text, encoding='utf-8')
    return len(pages)


def make_web(entrant, engine, helix):
    """A JS engine's entrant: its brief, its packages installed, helix's run.cjs and
    index.html, the spec and assets, and (pixi) PixiJS's docs."""
    wardens = helix / 'docs' / 'trials' / 'templates' / 'wardens'
    own = TRIAL / 'pixi' if engine == 'pixi' else wardens / 'three'
    entrant.mkdir(parents=True)
    brief = (own / 'brief.md').read_text(encoding='utf-8')
    (entrant / 'brief.md').write_text(brief.replace('{DIR}', str(entrant)), encoding='utf-8')
    for name in ('package.json', 'package-lock.json'):
        shutil.copy(own / name, entrant / name)
    for name in ('run.cjs', 'index.html'):
        shutil.copy(wardens / 'three' / name, entrant / name)
    (entrant / 'src').mkdir()
    subprocess.run(['npm', 'ci', '--no-audit', '--no-fund'], cwd=entrant, check=True, stdout=subprocess.DEVNULL)
    shutil.copy(wardens / 'spec.md', entrant / 'spec.md')
    shutil.copytree(wardens / 'assets', entrant / 'assets')
    if engine == 'pixi':
        print(f'run_entrant: {mirror_docs(PIXI_DOCS, entrant / "docs")} pages of PixiJS\'s docs in {entrant / "docs"}')


def make(entrant, libwgf, helix):
    """The entrant's directory: a new game, helix's spec and assets, the brief, the docs."""
    import headers
    import jsbinding
    import llms
    wardens = helix / 'docs' / 'trials' / 'templates' / 'wardens'
    subprocess.run([sys.executable, str(libwgf / 'wgf'), 'new', str(entrant), '--name', NAME], check=True,
                   stdout=subprocess.DEVNULL)
    shutil.rmtree(entrant / 'assets')
    shutil.copytree(wardens / 'assets', entrant / 'assets')
    shutil.copy(wardens / 'spec.md', entrant / 'spec.md')
    brief = BRIEF.read_text(encoding='utf-8')
    for key, value in (('{DIR}', entrant), ('{NAME}', NAME), ('{HOME}', libwgf / HOME)):
        brief = brief.replace(key, str(value))
    (entrant / 'brief.md').write_text(brief, encoding='utf-8')
    api = entrant / 'docs' / 'api'
    api.mkdir(parents=True)
    for name in ('README.md', 'wgf.d.ts', 'wgf-typed.d.ts'):
        shutil.copy(libwgf / 'bindings' / 'js' / name, api / name)
    # a file a type, cut from wgf-typed.d.ts, for llms.txt's line a type to link
    (api / 'types').mkdir()
    for typed, text in jsbinding.typed_sections((api / 'wgf-typed.d.ts').read_text(encoding='utf-8')).items():
        (api / 'types' / f'{typed}.d.ts').write_text(text, encoding='utf-8')
    shutil.copy(libwgf / 'docs' / 'BINDINGS.md', api / 'BINDINGS.md')
    for example in sorted(p for p in (libwgf / 'examples' / 'c').iterdir() if p.is_dir()):
        sources = sorted(p for p in example.iterdir() if p.suffix in ('.c', '.h'))
        if sources:
            (entrant / 'docs' / 'examples' / example.name).mkdir(parents=True)
            for source in sources:
                shutil.copy(source, entrant / 'docs' / 'examples' / example.name / source.name)
    api_read = headers.read(libwgf, None, None)
    if api_read is None:
        sys.exit('run_entrant: no clang (Emscripten brings one) to read the headers for docs/llms.txt')
    (entrant / 'docs' / 'llms.txt').write_text(
        llms.index(api_read, lambda name: f'api/types/{name}.d.ts', lambda name: f'examples/{name}/main.c',
                   'api/README.md', libwgf), encoding='utf-8')


C_MAIN = """#include <stddef.h>

#include "wgf_app.h"
#include "wgf_asset.h"
#include "wgf_color.h"
#include "wgf_draw.h"
#include "wgf_render.h"
#include "wgf_window.h"

/* A starting application: a window, cleared, with a line of text. Replace it. */

static void init(void *user)
{
    (void)user;
    wgf_asset_set_host("../assets"); /* the game's files: assets/, beside build/ where the application is */
    wgf_render_set_clear_color(wgf_color_make(12, 14, 22, 255));
}

static void frame(void *user)
{
    (void)user;
    wgf_draw_text(0, "{NAME}", 12, 12, 20, WGF_COLOR_WHITE);
}

int main(int argc, char **argv)
{
    (void)argc, (void)argv;
    wgf_window_set_title("{NAME}");
    wgf_window_set_size(1280, 720);
    wgf_app_run(init, NULL, frame, NULL, NULL);
    return 0;
}
"""
C_CMAKE = """# {NAME}, built against a staged libwgf: every .c file in src/.
cmake_minimum_required(VERSION 3.21)
project({NAME} LANGUAGES C)
set(WGF_HOME_USED "{HOME}" CACHE INTERNAL "The libwgf this build was configured with")
include("{LIBWGF}/examples/c/wgf_example.cmake")
file(GLOB sources CONFIGURE_DEPENDS src/*.c)
wgf_example({NAME} ${sources})
"""
def make_native(entrant, engine, libwgf, helix):
    """A C entrant's directory: a small project built against libwgf's staged variant,
    helix's spec and assets, the brief, and the docs: libwgf's headers, its C examples, and
    their index."""
    import headers
    import llms
    wardens = helix / 'docs' / 'trials' / 'templates' / 'wardens'
    home = libwgf / HOME
    fill = lambda text: text.replace('{NAME}', NAME).replace('{HOME}', home.as_posix()).replace('{LIBWGF}', str(libwgf))  # noqa: E731
    (entrant / 'src').mkdir(parents=True)
    shutil.copytree(wardens / 'assets', entrant / 'assets')
    shutil.copy(wardens / 'spec.md', entrant / 'spec.md')
    brief = (TRIAL / engine / 'brief.md').read_text(encoding='utf-8')
    for key, value in (('{DIR}', entrant), ('{NAME}', NAME), ('{HOME}', home)):
        brief = brief.replace(key, str(value))
    (entrant / 'brief.md').write_text(brief, encoding='utf-8')
    shutil.copytree(home / 'include', entrant / 'docs' / 'include')
    for example in sorted(p for p in (libwgf / 'examples' / 'c').iterdir() if p.is_dir()):
        sources = sorted(p for p in example.iterdir() if p.suffix in ('.c', '.h'))
        if sources:
            (entrant / 'docs' / 'examples' / example.name).mkdir(parents=True)
            for source in sources:
                shutil.copy(source, entrant / 'docs' / 'examples' / example.name / source.name)
    api_read = headers.read(libwgf, None, None)
    if api_read is None:
        sys.exit('run_entrant: no clang (Emscripten brings one) to read the headers for docs/llms.txt')
    (entrant / 'docs' / 'llms.txt').write_text(
        llms.index_c(api_read, lambda name: f'include/{name}', lambda name: f'examples/{name}/main.c', libwgf),
        encoding='utf-8')
    (entrant / 'CMakeLists.txt').write_text(fill(C_CMAKE), encoding='utf-8')
    (entrant / 'src' / 'main.c').write_text(fill(C_MAIN), encoding='utf-8')

def native_sandbox(entrant, libwgf, claude_json):
    """bubblewrap's arguments for a C entrant: the libwgf entrant's walls, the worktree
    read-only whole (it builds in its own directory, against the staged variant), its bindings'
    and games' sources and its docs hidden."""
    home = Path.home()
    args = ['bwrap', '--ro-bind', '/', '/', '--dev', '/dev', '--proc', '/proc', '--tmpfs', '/tmp', '--ro-bind', '/tmp/.X11-unix',
            '/tmp/.X11-unix', '--tmpfs', f'/run/user/{os.getuid()}', '--tmpfs', str(home)]
    for path in (home / '.local/bin', home / '.local/share/claude', home / 'toolchains', home / '.cache/libwgf', libwgf):
        if path.exists():
            args += ['--ro-bind', str(path), str(path)]
    for path in (home / '.claude', entrant, entrant.parent / '.home' / entrant.name):
        args += ['--bind', str(path), str(path)]
    for path in (libwgf / 'games', libwgf / 'docs', libwgf / 'bindings', libwgf / 'build'):
        args += ['--tmpfs', str(path)]
    return args + ['--file', str(claude_json.fileno()), str(home / '.claude.json'), '--unshare-pid', '--die-with-parent',
                   '--chdir', str(entrant), '--']


def environment(entrant, libwgf, display):
    """The entrant's environment: the private display's, without sound, D-Bus, or a parent
    session, `wgf` on its PATH, and saves and a cache of its own (libwgf's user cache
    linked in, read-only)."""
    env = dict(os.environ, DISPLAY=display, LIBGL_ALWAYS_SOFTWARE='1', XDG_SESSION_TYPE='x11')
    # every Claude Code variable, so the entrant starts as a session of its own, not a child of this one: a
    # list of names missed CLAUDE_CODE_CHILD_NOTES_DIR (libwgf-beef's dry run, 2026-12-11)
    gone = ('XAUTHORITY', 'WAYLAND_DISPLAY', 'DBUS_SESSION_BUS_ADDRESS')
    for k in [k for k in env if k in gone or k.startswith('CLAUDE')]:
        env.pop(k)
    env['PATH'] = f'{libwgf}{os.pathsep}{env.get("PATH", "")}'
    home = entrant.parent / '.home' / entrant.name
    env.update(XDG_DATA_HOME=str(home / 'data'), XDG_CACHE_HOME=str(home / 'cache'))
    (home / 'data').mkdir(parents=True, exist_ok=True)
    (home / 'cache').mkdir(parents=True, exist_ok=True)
    cache = home / 'cache' / 'libwgf'
    if not cache.exists():
        cache.symlink_to(Path.home() / '.cache' / 'libwgf')
    alsa = home / 'alsa.conf'
    alsa.write_text('pcm.!default { type null }\n', encoding='utf-8')
    env.update(PULSE_SERVER='unix:/nonexistent', ALSA_CONFIG_PATH=str(alsa))
    return env


def playwright(helix):
    """Playwright's package, for a JS engine's run.cjs: HELIX_PLAYWRIGHT's, else helix's tools'."""
    return Path(os.environ.get('HELIX_PLAYWRIGHT', helix / 'build/tools/node_modules/playwright'))


def web_environment(entrant, helix, display):
    """A JS engine's entrant's environment: the libwgf entrant's, less libwgf, with
    Playwright and its browsers for run.cjs."""
    env = environment(entrant, ROOT, display)
    env['PATH'] = env['PATH'].split(os.pathsep, 1)[1]
    env.pop('NODE_EXTRA_CA_CERTS', None)  # outside the sandbox's home
    env.update(HELIX_PLAYWRIGHT=str(playwright(helix)), PLAYWRIGHT_BROWSERS_PATH=str(PLAYWRIGHT_BROWSERS))
    return env


def web_sandbox(entrant, helix, claude_json):
    """bubblewrap's arguments for a JS engine's entrant: the libwgf entrant's walls, with
    Playwright and its browsers read-only, and without libwgf."""
    home = Path.home()
    args = ['bwrap', '--ro-bind', '/', '/', '--dev', '/dev', '--proc', '/proc', '--tmpfs', '/tmp', '--ro-bind', '/tmp/.X11-unix',
            '/tmp/.X11-unix', '--tmpfs', f'/run/user/{os.getuid()}', '--tmpfs', str(home)]
    for path in (home / '.local/bin', home / '.local/share/claude', home / 'toolchains', PLAYWRIGHT_BROWSERS,
                 playwright(helix).parent):
        if path.exists():
            args += ['--ro-bind', str(path), str(path)]
    for path in (home / '.claude', entrant, entrant.parent / '.home' / entrant.name):
        args += ['--bind', str(path), str(path)]
    return args + ['--file', str(claude_json.fileno()), str(home / '.claude.json'), '--unshare-pid', '--die-with-parent',
                   '--chdir', str(entrant), '--']


def sandbox(entrant, libwgf, claude_json):
    """bubblewrap's arguments for the entrant's sandbox; claude_json is ~/.claude.json open
    for reading, copied into its home."""
    home = Path.home()
    args = ['bwrap', '--ro-bind', '/', '/', '--dev', '/dev', '--proc', '/proc', '--tmpfs', '/tmp', '--ro-bind', '/tmp/.X11-unix',
            '/tmp/.X11-unix', '--tmpfs', f'/run/user/{os.getuid()}', '--tmpfs', str(home)]
    for path in (home / '.local/bin', home / '.local/share/claude', home / 'toolchains', home / '.cache/libwgf', libwgf):
        if path.exists():
            args += ['--ro-bind', str(path), str(path)]
    for path in (home / '.claude', libwgf / 'build', entrant, entrant.parent / '.home' / entrant.name):
        args += ['--bind', str(path), str(path)]
    for path in (libwgf / 'games', libwgf / 'docs'):
        args += ['--tmpfs', str(path)]
    return args + ['--file', str(claude_json.fileno()), str(home / '.claude.json'), '--unshare-pid', '--die-with-parent',
                   '--chdir', str(entrant), '--']


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('entrant', type=Path)
    parser.add_argument('--engine', choices=('libwgf', 'c', 'pixi', 'three'), default='libwgf')
    parser.add_argument('--libwgf', type=Path, help='the worktree of libwgf being tried (--engine libwgf)')
    parser.add_argument('--helix', type=Path, default=ROOT.parent / 'helix', help="helix's checkout (its Wardens template)")
    parser.add_argument('--model', default='sonnet')
    parser.add_argument('--hours', type=float, default=3)
    parser.add_argument('--command')
    parser.add_argument('--who', default='libwgf', help="the session the run is quiet-turn's (libwgf's by default)")
    args = parser.parse_args()
    queue = shutil.which('quiet-turn')
    if (queue and not args.command and not os.environ.get('WGF_ENTRANT_QUEUED')
            and 'machine' not in os.environ.get('QUIET_TURN_HELD', '').split(',')):
        os.environ['WGF_ENTRANT_QUEUED'] = '1'  # the run within it doesn't queue again
        os.execv(queue, [queue, 'build', '--who', args.who, '--trial', '--expect', '45', '--note',
                         f'Wardens entrant {args.entrant.name}', '--',
                         sys.executable, os.path.abspath(sys.argv[0]), *sys.argv[1:]])
    entrant, helix = args.entrant.resolve(), args.helix.resolve()
    if not (helix / 'docs/trials/templates/wardens/spec.md').exists():
        sys.exit(f"run_entrant: {helix} doesn't have docs/trials/templates/wardens/spec.md (helix's checkout: --helix)")
    if args.engine in ('pixi', 'three'):
        return run_web(entrant, args, helix)
    if args.engine == 'c':
        return run_native(entrant, args, helix)
    if args.libwgf is None:
        sys.exit('run_entrant: --libwgf names the worktree a libwgf entrant builds against')
    libwgf = args.libwgf.resolve()
    missing = [v for v in GAME_VARIANTS if not (libwgf / HOME / 'lib' / 'wasm32' / v.split('-', 1)[1] /
                                                'wgf-host.wasm').exists()]
    if missing:
        sys.exit(f'run_entrant: {libwgf} doesn\'t have {", ".join(missing)} staged: '
                 + '; '.join(f'tools/stage_variant.py {v}' for v in missing))
    if not BRIEF.exists():
        sys.exit(f'run_entrant: no JS entrant\'s brief ({BRIEF.relative_to(ROOT).as_posix()}): one is written before '
                 'a JS entrant runs')
    if not shutil.which('bwrap') or not browser.find_xvfb():
        sys.exit('run_entrant: requires bubblewrap (bwrap) and Xvfb')
    free = shutil.disk_usage(libwgf).free
    if free < FREE_GB * 2**30:
        sys.exit(f'run_entrant: {free / 2**30:.1f} GB free; an entrant requires {FREE_GB} (a full disk fails its builds as if its code did)')
    mark = libwgf / '.entrant'
    if mark.exists() and mark.read_text(encoding='utf-8').strip() != str(entrant):
        sys.exit(f'run_entrant: {libwgf} is {mark.read_text(encoding="utf-8").strip()}\'s; each entrant builds against a worktree of its own')
    mark.write_text(str(entrant) + '\n', encoding='utf-8')
    probe = entrant if entrant.exists() else entrant.parent
    probe.mkdir(parents=True, exist_ok=True)
    if subprocess.run(['git', '-C', str(probe), 'rev-parse'], capture_output=True).returncode == 0:
        sys.exit(f'run_entrant: {entrant} is inside a git repository, whose commit messages the entrant would read')
    if not entrant.exists():
        make(entrant, libwgf, helix)
    elif not args.command:
        sys.exit(f'run_entrant: {entrant} is there already; an entrant starts from a directory of its own')

    return start(entrant, args, lambda display: environment(entrant, libwgf, display),
                 lambda claude_json: sandbox(entrant, libwgf, claude_json))


def run_native(entrant, args, helix):
    """A C entrant on libwgf: created, then run as a JS one is. It builds in its own
    directory against the worktree's staged variant, which it only reads, so entrants share a
    worktree."""
    if args.libwgf is None:
        sys.exit('run_entrant: --libwgf names the worktree a libwgf entrant builds against')
    libwgf = args.libwgf.resolve()
    if not (libwgf / NATIVE_OUT / 'lib').is_dir():
        sys.exit(f'run_entrant: {libwgf} doesn\'t have a staged {NATIVE_OUT.as_posix()} '
                 '(tools/stage_variant.py linux-x64-debug)')
    if not shutil.which('bwrap') or not browser.find_xvfb():
        sys.exit('run_entrant: requires bubblewrap (bwrap) and Xvfb')
    probe = entrant if entrant.exists() else entrant.parent
    probe.mkdir(parents=True, exist_ok=True)
    if subprocess.run(['git', '-C', str(probe), 'rev-parse'], capture_output=True).returncode == 0:
        sys.exit(f'run_entrant: {entrant} is inside a git repository, whose commit messages the entrant would read')
    if not entrant.exists():
        make_native(entrant, args.engine, libwgf, helix)
    elif not args.command:
        sys.exit(f'run_entrant: {entrant} is there already; an entrant starts from a directory of its own')
    return start(entrant, args, lambda display: environment(entrant, libwgf, display),
                 lambda claude_json: native_sandbox(entrant, libwgf, claude_json))


def run_web(entrant, args, helix):
    """A JS engine's entrant: created, then run as a libwgf one is."""
    if not (playwright(helix) / 'package.json').exists():
        sys.exit(f"run_entrant: no Playwright at {playwright(helix)} (helix's build/tools, or HELIX_PLAYWRIGHT)")
    if not shutil.which('bwrap') or not browser.find_xvfb():
        sys.exit('run_entrant: requires bubblewrap (bwrap) and Xvfb')
    probe = entrant if entrant.exists() else entrant.parent
    probe.mkdir(parents=True, exist_ok=True)
    if subprocess.run(['git', '-C', str(probe), 'rev-parse'], capture_output=True).returncode == 0:
        sys.exit(f'run_entrant: {entrant} is inside a git repository, whose commit messages the entrant would read')
    if not entrant.exists():
        make_web(entrant, args.engine, helix)
    elif not args.command:
        sys.exit(f'run_entrant: {entrant} is there already; an entrant starts from a directory of its own')
    return start(entrant, args, lambda display: web_environment(entrant, helix, display),
                 lambda claude_json: web_sandbox(entrant, helix, claude_json))


def transcript_totals(entrant):
    """The entrant's whole session, summed from its transcript, the newest under ~/.claude/projects
    for its directory (Claude Code names that directory for the path, each character but a letter
    or a digit a hyphen): its assistant messages (a message written in several entries, a content
    block each, counted once), its tokens, and its first and last entries' times. claude's own
    result.json can hold less: a session woken again after its answer (a Monitor's) reports that
    turn alone (libwgf-beef's beef.002: 1 turn of 62 tokens, where the session had 87 messages)."""
    import json
    import re
    folder = Path.home() / '.claude' / 'projects' / re.sub(r'[^A-Za-z0-9]', '-', str(entrant))
    transcripts = sorted(folder.glob('*.jsonl'), key=lambda p: p.stat().st_mtime) if folder.is_dir() else []
    usage = {'input_tokens': 0, 'output_tokens': 0, 'cache_creation_input_tokens': 0, 'cache_read_input_tokens': 0}
    seen, times = set(), []
    if transcripts:
        for line in transcripts[-1].read_text(encoding='utf-8', errors='replace').splitlines():
            try:
                entry = json.loads(line)
            except ValueError:
                continue
            if not isinstance(entry, dict):
                continue
            if entry.get('timestamp'):
                times.append(entry['timestamp'])
            message = entry.get('message')
            if entry.get('type') != 'assistant' or not isinstance(message, dict) or message.get('id') in seen:
                continue
            seen.add(message.get('id'))
            for key in usage:
                usage[key] += int((message.get('usage') or {}).get(key) or 0)
    return {'transcript': str(transcripts[-1]) if transcripts else None, 'assistant_messages': len(seen),
            'usage': usage, 'first': min(times) if times else None, 'last': max(times) if times else None}


def from_transcript(entrant, hours):
    """result.json for an entrant stopped at its deadline, which wrote none: its transcript's totals.
    num_turns is left null: claude's counts more than its messages (64 to 54 in libwgf-beef's
    beef.001). Its cost isn't worked out: no price is kept here."""
    import json
    totals = transcript_totals(entrant)
    result = {'type': 'result', 'subtype': 'error_timeout', 'is_error': True, 'duration_ms': int(hours * 3600 * 1000),
              'num_turns': None, 'assistant_messages': totals['assistant_messages'], 'usage': totals['usage'],
              'total_cost_usd': None, 'transcript': totals['transcript'],
              'note': 'stopped at its deadline: made by run_entrant.py from the transcript'}
    (entrant / 'result.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')


def start(entrant, args, make_env, make_wrap):
    """The entrant's session, on a private display, in its sandbox, with its deadline."""
    run = browser.RunProcesses('entrant')
    run.install_handlers()
    try:
        env = make_env(browser.start_xvfb(run))
        with open(Path.home() / '.claude.json', 'rb') as claude_json:
            wrap = make_wrap(claude_json)
            fds = (claude_json.fileno(),)
            if args.command:
                return subprocess.run(wrap + ['bash', '-c', args.command], env=env, pass_fds=fds).returncode
            log(entrant, 'start')
            brief = (entrant / 'brief.md').read_text(encoding='utf-8')
            command = ['claude', '-p', brief, '--model', args.model, '--output-format', 'json',
                       '--tools', TOOLS, '--allowedTools', TOOLS]
            with open(entrant / 'result.json', 'w') as out, open(entrant / 'stderr.log', 'w') as err:
                try:
                    code = subprocess.run(wrap + command, env=env, stdout=out, stderr=err, pass_fds=fds,
                                          timeout=args.hours * 3600).returncode
                except subprocess.TimeoutExpired:
                    code = 'timeout'
            if code == 'timeout':  # result.json closed, empty: made from the transcript
                from_transcript(entrant, args.hours)
            import json
            (entrant / 'transcript.json').write_text(json.dumps(transcript_totals(entrant), indent=2) + '\n',
                                                     encoding='utf-8')
            log(entrant, f'end exit {code}')
            return 0
    finally:
        run.stop()


if __name__ == '__main__':
    sys.exit(main())
