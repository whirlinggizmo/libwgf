#!/usr/bin/env python3
"""Web sizes, measured: every example and every game export, beside libwgt's and
wgrender-c's same applications, in docs/benchmarks.md; and a check against the committed
baseline.

    tools/measure_sizes.py [--references] [--write [--accept REASON]] [--check] [--render] [--only NAME[,NAME...] | --shard K/N]

libwgf's applications are built in wasm32-release, as a page ships them: each C example
(tools/examples.py), each game's web export and the game rung's (examples/sizes/game/,
helix-raylib's 10-game) (wgf export --web: its trimmed host, its
page, its application), and each JS example (examples/js/, its host and JS binding trimmed
alike: js:<name>). For each, the wasm and the JS, raw, gzip -9, and brotli -q 11 (when
the brotli tool or module is there); a game's JS is its host's, the JS binding's, and
its application's (every module), and the binding's share is given too.

  --references  build libwgt's and wgrender-c's release web examples from their
                checkouts beside this one (../libwgt, ../wgrender-c), read-only: each is
                configured, built, and staged under build/compare/, never in its repo
                (wgrender-c's own build, its WGR_OUT there; libwgt's library installed
                there, each example built against it); their numbers, with their
                commits, go in the baseline. Without it, the baseline's are retained.
  --write       write docs/benchmarks.json (the baseline: every number, and where each
                library was measured from) and docs/benchmarks.md (the tables)
                It refuses to while an application is past --check's limit, as its growth is to be
                explained and reduced first (CONVENTIONS.md, "Guards")
  --accept REASON
                with --write: accept that growth, Rob's to approve, REASON recorded with it
  --render      write docs/benchmarks.md from docs/benchmarks.json, without measuring anything (what
                tools/bench/measure_frames.py runs after recording its frame times there)
  --check       measure libwgf's applications and compare each with the baseline: one more
                than TOLERANCE larger (gzip, wasm and JS together) fails; one smaller
                recommends --write, for a new baseline.
  --shard K/N   only the K-th of N shares of libwgf's applications (every N-th by name, from
                the K-th), so N machines measure them all at once: CI's sizes jobs

ROWS places libwgf's examples beside the references': each with libwgt's and wgrender-c's
application nearest it, for the reader, not as a target (libwgf does more than either now:
docs/HISTORY.md, "The size table beside its references"), and a note where libwgf's is a
different application. LADDER is the feature cost ladder: applications in examples/sizes/ that each
add one thing. Standard library only.
"""
import argparse
import gzip
import json
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import examples  # noqa: E402
import variants  # noqa: E402
import webhost  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
BASELINE = ROOT / 'docs' / 'benchmarks.json'
TABLE = ROOT / 'docs' / 'benchmarks.md'
COMPARE = ROOT / 'build' / 'compare'
LIBWGT = ROOT.parent / 'libwgt'
WGRENDER = ROOT.parent / 'wgrender-c'
TOLERANCE = (0.01, 1024)  # a regression is more than 1%, and more than 1 KB, of gzip

# (libwgf's application, libwgt's, wgrender-c's, a note): the application of each reference nearest
# libwgf's, for the reader to set beside it; the note, where libwgf's is a different application,
# states how, so its size isn't read as a like-for-like one (each example's header has the rest).
ROWS = [
    ('app-skeleton', 'app-skeleton', None, ''),
    ('app-hello', 'app-hello', 'hello', ''),
    ('app-window', 'app-window', 'window', ''),
    ('app-tick', 'app-tick', 'tick', ''),
    ('app-gamepad', 'app-gamepad', 'gamepad', ''),
    ('app-touch', 'app-touch', 'touch', ''),
    ('gfx-font', 'gfx-font', 'font', ''),
    ('gfx-hello3d', 'gfx-hello3d', 'hello3d', ''),
    ('gfx-meshes', None, 'meshes', ''),
    ('gfx-model', 'gfx-model', 'model',
     "libwgf's is its own: the toy car (tools/gen_model.py), its parts found by name, under a camera that "
     "circles or flies; the references' is an animated character (libwgf's gfx-skinning)"),
    ('gfx-materials', None, 'materials',
     "libwgf's spheres are generated and a gold torus stands where wgrender-c's animated character is"),
    ('gfx-lights', None, 'lights',
     "libwgf's models are generated capsules where wgrender-c's are animated characters, and its lit "
     "billboards don't have a normal map"),
    ('gfx-shadows', 'gfx-shadows', 'shadows', ''),
    ('gfx-instancing', 'gfx-instancing', 'instancing', ''),
    ('gfx-environment', 'gfx-environment', 'environment', ''),
    ('gfx-textures', 'gfx-textures', 'textures', ''),
    ('gfx-render-target', 'gfx-render-target', 'render_target', ''),
    ('gfx-postprocess', 'gfx-postprocess', 'postprocess', ''),
    ('gfx-shaders', 'gfx-shaders', 'shaders',
     "libwgf's leaves out the logo's sprite effects (libwgt's sprite effects shader isn't ported, and a 2D "
     "layer's sprite doesn't use a material); the rest is libwgt's"),
    ('gfx-sprite3d', 'gfx-sprite3d', 'sprite3d', ''),
    ('gfx-text3d', 'gfx-text3d', 'text3d', ''),
    ('gfx-sprite2d', 'gfx-sprite2d', 'sprite2d', ''),
    ('gfx-particles', 'gfx-particles', 'particles', ''),
    ('gfx-tilemap', 'gfx-tilemap', 'tilemap',
     "libwgf's is its own: a Tiled map, its objects made actors from a scene file's prefabs, a body sliding on "
     "its cells, and a painted trail; the references' is a map of sprites with coins the pointer picks"),
    ('audio-music', 'audio-music', 'audio', ''),
    ('asset-fetch', None, 'fetch', ''),
    ('asset-force-fetch', None, 'force_fetch', ''),
    ('asset-loading', None, 'loading',
     "libwgf's loads textures and sounds of like weight where wgrender-c's loads models and environments"),
]
# The feature cost ladder: the skeleton, then each step adding one thing to the one
# before (examples/sizes/), and the steps still to come with what will bring them.
LADDER = [
    ('app-skeleton', 'skeleton: a window cleared each frame'),
    ('ladder-1-text', '+ text'),
    ('ladder-2-textures', '+ textures'),
    ('ladder-3-sprites', '+ 2D sprites'),
    ('ladder-4-ecs', '+ ecs'),
    ('ladder-5-ui', '+ ui'),
    ('ladder-6-model', '+ 3D model'),
    ('ladder-7-physics3d', '+ physics3d'),
    ('ladder-8-shadows', '+ lights and shadows'),
    ('ladder-9-environment', '+ environment'),
    (None, '+ skinning (milestone 2)'),
]
LADDER_DIR = ROOT / 'examples' / 'sizes'


def brotli_size(data):
    try:
        import brotli
        return len(brotli.compress(data, quality=11))
    except ImportError:
        tool = shutil.which('brotli')
        if tool is None:
            return None
        return len(subprocess.run([tool, '-q', '11', '-c'], input=data, capture_output=True, check=True).stdout)


def measure(wasm_files, js_files):
    """One application's sizes, bytes: raw, gzip -9, and brotli, for its wasm and its JS; and
    of its JS, the JS binding's (wgf.js, and its typed layer, wgf-typed.js), when it has one."""
    out = {}
    binding = [f for f in js_files if Path(f).name in ('wgf.js', 'wgf-typed.js')]
    for kind, files in (('wasm', wasm_files), ('js', js_files), ('binding', binding)):
        if not files:
            continue
        data = b''.join(Path(f).read_bytes() for f in files)
        out[kind] = {'raw': len(data), 'gz': sum(len(gzip.compress(Path(f).read_bytes(), 9)) for f in files)}
        br = [brotli_size(Path(f).read_bytes()) for f in files]
        out[kind]['br'] = None if None in br else sum(br)
    return out


def total(sizes, key='gz'):
    if sizes is None or sizes['wasm'][key] is None:
        return None
    return sizes['wasm'][key] + sizes['js'][key]


def run(command, cwd=ROOT, what='', log=None):
    done = subprocess.run([str(c) for c in command], cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True, errors='replace')
    if log is not None:
        Path(log).write_text(done.stdout)
    if done.returncode != 0:
        raise RuntimeError(f'{what} failed:\n' + '\n'.join(done.stdout.strip().splitlines()[-20:]))
    return done.stdout


def commit(repo):
    return run(['git', '-C', repo, 'log', '-1', '--format=%h %cs'], what='git').strip()


def toolchain():
    return examples.emscripten_toolchain()


# ---- libwgf ------------------------------------------------------------------------------

def libwgf_examples(only):
    variant = variants.web(debug=False)
    examples.prepare(variant)
    site = variants.applications(variant)
    out = {}
    for name in examples.names():
        if only and name not in only:
            continue
        examples.build(variant, name)
        out[name] = measure([site / name / f'{name}.wasm'], [site / name / f'{name}.js'])
    for source in sorted(LADDER_DIR.iterdir()) if LADDER_DIR.is_dir() else []:
        if not (source / 'CMakeLists.txt').exists() or (only and source.name not in only):
            continue
        examples.build_at(variant, source.name, source)
        out[source.name] = measure([site / source.name / f'{source.name}.wasm'],
                                   [site / source.name / f'{source.name}.js'])
    return out


def game_dirs():
    """Every application measured as a game's web export is: each game, and the game rung
    (examples/sizes/game/, helix-raylib's game rung written on libwgf)."""
    found = []
    for parent in (ROOT / 'games', LADDER_DIR):
        found += [d for d in parent.iterdir() if (d / 'wgf.json').exists()] if parent.is_dir() else []
    return sorted(found)


def libwgf_games(only):
    examples.prepare_games(['export'])  # the wgf tool exports against what is staged
    out = {}
    for game in game_dirs():
        name = json.loads((game / 'wgf.json').read_text())['name']
        if only and f'game:{name}' not in only and name not in only:
            continue
        dest = ROOT / 'build' / 'sizes' / name
        run([sys.executable, ROOT / 'wgf', 'export', '--web', '--out', dest], cwd=game, what=f'exporting {name}')
        web = dest / 'web'
        out[f'game:{name}'] = measure([web / 'wgf-host.wasm'], sorted(p for p in web.rglob('*.js') if p.relative_to(web).parts[0] != 'assets'))
    return out


def libwgf_js_examples(only):
    """Each JS example as a release export is: its host and binding trimmed to the calls
    and enums it names (tools/webhost.py's build_js_example)."""
    out = {}
    for example in sorted(p for p in webhost.JS_EXAMPLES.iterdir() if (p / 'main.js').is_file()):
        name = f'js:{example.name}'
        if only and name not in only:
            continue
        site = webhost.build_js_example(example, variants.web(debug=False),
                                        ROOT / 'build' / 'sizes' / f'js-{example.name}', trimmed=True)
        modules = sorted(p for p in site.glob('*.js') if p.name != 'wgf-host.js')
        out[name] = measure([site / 'wgf-host.wasm'], [site / 'wgf-host.js', *modules])
    return out


def application_names():
    """Every application of libwgf's measured: the C examples, the ladder, each game, each JS
    example, by the names their rows have."""
    names = list(examples.names())
    names += [d.name for d in LADDER_DIR.iterdir() if (d / 'CMakeLists.txt').exists()] if LADDER_DIR.is_dir() else []
    names += [f'game:{json.loads((g / "wgf.json").read_text())["name"]}' for g in game_dirs()]
    names += [f'js:{p.name}' for p in webhost.JS_EXAMPLES.iterdir() if (p / 'main.js').is_file()]
    return sorted(names)


def shard(text):
    """--shard K/N's applications: every N-th of them by name, from the K-th."""
    k, n = (int(part) for part in text.split('/'))
    if not 1 <= k <= n:
        raise SystemExit(f'measure_sizes: --shard {text}: K must be 1 to N')
    return set(application_names()[k - 1::n])


# ---- the references --------------------------------------------------------------------

def build_wgrender():
    """wgrender-c's release web examples, built from its checkout into build/compare/."""
    work, out = COMPARE / 'wgrender-wasm', COMPARE / 'wgrender-out'
    run(['cmake', '-S', WGRENDER, '-B', work, '-G', 'Ninja', f'-DCMAKE_TOOLCHAIN_FILE={toolchain()}',
         '-DWGR_EXAMPLES=ON', '-DWGR_WEB=ON', f'-DWGR_OUT={out}'], what='configuring wgrender-c')
    run(['cmake', '--build', work], what='building wgrender-c')
    site = out / 'site'
    return {js.stem: measure([js.with_suffix('.wasm')], [js]) for js in sorted(site.glob('*.js'))
            if js.with_suffix('.wasm').exists()}


def build_libwgt():
    """libwgt's release web examples: its library built and installed into build/compare/,
    each example built against that, as an application outside libwgt is."""
    work, staged, site = COMPARE / 'libwgt-wasm', COMPARE / 'libwgt-out', COMPARE / 'libwgt-site'
    run(['cmake', '-S', LIBWGT, '-B', work, '-G', 'Ninja', f'-DCMAKE_TOOLCHAIN_FILE={toolchain()}', '-DWGT_WEB=ON',
         '-DCMAKE_BUILD_TYPE=Release', f'-DCMAKE_INSTALL_PREFIX={staged}'], what='configuring libwgt')
    run(['cmake', '--build', work], what='building libwgt')
    run(['cmake', '--install', work], what='staging libwgt')
    out = {}
    for d in sorted((LIBWGT / 'examples' / 'c').iterdir()):
        if not (d / 'CMakeLists.txt').exists() or not (d / 'index.html').exists():
            continue  # one without its page would write it into libwgt's checkout
        build = COMPARE / 'libwgt-examples' / d.name
        run(['cmake', '-S', d, '-B', build, '-G', 'Ninja', f'-DCMAKE_TOOLCHAIN_FILE={toolchain()}',
             '-DCMAKE_BUILD_TYPE=Release', f'-DWGT_OUT={staged}', f'-DCMAKE_RUNTIME_OUTPUT_DIRECTORY={site}'],
            what=f'configuring libwgt {d.name}')
        run(['cmake', '--build', build], what=f'building libwgt {d.name}')
        out[d.name] = measure([site / d.name / f'{d.name}.wasm'], [site / d.name / f'{d.name}.js'])
    return out


def references():
    found = {}
    for name, repo, build in (('libwgt', LIBWGT, build_libwgt), ('wgrender-c', WGRENDER, build_wgrender)):
        if not (repo / 'CMakeLists.txt').exists():
            print(f'measure_sizes: SKIPPING {name} (no checkout at {repo})')
            continue
        before = run(['git', '-C', repo, 'status', '--porcelain'], what='git status')
        print(f'measure_sizes: building {name} ({commit(repo)}) under {COMPARE}', flush=True)
        found[name] = {'commit': commit(repo), 'applications': build()}
        if run(['git', '-C', repo, 'status', '--porcelain'], what='git status') != before:
            raise RuntimeError(f'building {name} changed its checkout ({repo}): it must be read only')
    return found


# ---- the table -------------------------------------------------------------------------

def kb(n):
    return '' if n is None else f'{n / 1024:.1f}'


def markdown(baseline):
    lib = baseline['libwgf']['applications']
    refs = baseline.get('references', {})
    wgt = refs.get('libwgt', {}).get('applications', {})
    wgr = refs.get('wgrender-c', {}).get('applications', {})
    lines = ['# Benchmarks: web sizes', '',
             'Generated by `tools/measure_sizes.py --write` from `benchmarks.json`, the baseline CI checks libwgf '
             'against (`--check`: an application more than 1% and 1 KB larger, gzipped, fails). Every application is a release web build, '
             'as a page ships it; sizes in KB. Why each number is what it is, and how it was found, is HISTORY.md\'s '
             '("Web sizes, measured" and after).', '',
             f'Measured from libwgf {baseline["libwgf"]["commit"]}'
             + ''.join(f', {n} {r["commit"]}' for n, r in refs.items()) + ', with Emscripten '
             + baseline.get('emscripten', '?') + '.', '',
             '## Beside the references', '',
             'Each libwgf example beside the nearest application of libwgt and of wgrender-c, the two libraries it was '
             'made from: gzip -9, its wasm and its JS together; brotli -q 11 in brackets. They are for reference, not '
             'targets: libwgf does more than either now. Most rows are the same application in each; a row marked with '
             'a note is a different application in libwgf, so its size is not like for like.', '',
             '| application | libwgf | libwgt | wgrender-c | |', '|---|---:|---:|---:|---|']

    def cell(sizes):
        if sizes is None:
            return '-'
        br = total(sizes, 'br')
        return kb(total(sizes)) + (f' ({kb(br)})' if br is not None else '')

    for ours, theirs, wgrender, note in ROWS:
        lines.append(f'| {ours}' + (f' / {theirs}' if theirs and theirs != ours else '')
                     + (f' / {wgrender}' if wgrender else '') + f' | {cell(lib.get(ours))} | '
                     + f'{cell(wgt.get(theirs)) if theirs else "-"} | {cell(wgr.get(wgrender)) if wgrender else "-"} | '
                     + (f'[note](#note-{ours})' if note else '') + ' |')
    lines += ['', '### Notes', '']
    for ours, theirs, wgrender, note in ROWS:
        if note:
            lines.append(f'- <a id="note-{ours}"></a>**{ours}**: {note} ([its header](../examples/c/{ours}/main.c)).')
    lines += ['', '## The feature cost ladder', '',
              'Applications that each add one thing to the one before (`examples/sizes/`): what each feature costs on its own '
              'is its row\'s increment, wasm and JS together, in gzip and in brotli. Rows to come state what brings them.',
              '', '| application | adds | total.gz | total.br | increment.gz | increment.br |', '|---|---|---:|---:|---:|---:|']
    before = before_br = None
    for name, adds in LADDER:
        sizes = lib.get(name) if name else None
        if sizes is None:
            lines.append(f'| {name or "-"} | {adds} | - | - | - | - |')
            continue
        now = total(sizes)
        br = total(sizes, 'br')
        inc = '' if before is None else f'+{kb(now - before)}'
        inc_br = '' if before_br is None or br is None else f'+{kb(br - before_br)}'
        lines.append(f'| {name} | {adds} | {kb(now)} | {kb(br) if br is not None else ""} | {inc} | {inc_br} |')
        before, before_br = now, br
    games = sorted(n for n in lib if n.startswith('game:'))
    if games:
        lines += ['', '## Games', '', 'Each game\'s web export: its host trimmed to the calls it makes, and its application '
                  '(the JS column is the host\'s, the JS binding\'s, and the application\'s); its page and assets aren\'t '
                  'counted.', '',
                  '| game | wasm | wasm.gz | js | js.gz | total.gz | total.br | budget |', '|---|---:|---:|---:|---:|---:|---:|---:|']
        for name in games:
            s = lib[name]
            budget = baseline['libwgf'].get('budgets', {}).get(name)
            lines.append(f'| {name[5:]} | {kb(s["wasm"]["raw"])} | {kb(s["wasm"]["gz"])} | {kb(s["js"]["raw"])} | '
                         f'{kb(s["js"]["gz"])} | {kb(total(s))} | {kb(total(s, "br"))} | {budget or ""} |')
    bound = sorted((n for n in lib if 'binding' in lib[n]), key=lambda n: total(lib[n]))
    if bound:
        lines += ['', '## The JS binding\'s share', '',
                  'Every application on the JS binding (`bindings/js/wgf.js`, and its typed layer, `wgf-typed.js`): a game reaches the host '
                  'through it, and a JS example is written on it. Its share is its trimmed copy\'s, the calls the application '
                  'makes; '
                  'gzip, brotli in brackets. Beside the same application on C (app-hello), it is what '
                  'the layer costs.', '',
                  '| application | total | wgf.js | share |', '|---|---:|---:|---:|']
        for name in bound:
            s = lib[name]
            binding = kb(s["binding"]["gz"]) + (f' ({kb(s["binding"]["br"])})' if s["binding"].get("br") is not None else '')
            lines.append(f'| {name} | {cell(s)} | {binding} | '
                         f'{100 * s["binding"]["gz"] / total(s):.1f}% |')
    frames = baseline.get('frames', {})
    if frames:
        lines += ['', '## Frame times', '',
                  'Each game\'s web export flown by its autopilot in a browser (`tools/bench/measure_frames.py`): '
                  'each frame\'s main-thread work, in milliseconds, as Chrome traced it, every frame of the run its '
                  'loading among them; and the garbage collections. Each row names the machine, the display, and the '
                  'CPU throttle it was measured on, and the commit: a row from another machine is not comparable.', '',
                  '| application | frames | mean | median | 95th | 99th | worst | over 16.7 | over 33 | collections (ms, longest) '
                  '| on |', '|---|---:|---:|---:|---:|---:|---:|---:|---:|---|---|']
        for name, f in sorted(frames.items()):
            lines.append(f'| {name} | {f["frames"]} | {f["mean"]} | {f["median"]} | {f["p95"]} | {f["p99"]} | {f["worst"]} | '
                         f'{f["over16"]} | {f["over33"]} | {f["gc"]} ({f["gcTotal"]}, {f["gcWorst"]}) | '
                         f'{f["cpu"]}, {f["gpu"]}, {f["display"]}, CPU throttled {f["throttle"]:g}x, '
                         f'{f["autopilot"]}, {f["commit"]} |')
    for name, bench in sorted(baseline.get('benches', {}).items()):
        counts = sorted({int(key.split('|')[1]) for key in bench['cases']})
        names = bench.get('order') or list(dict.fromkeys(key.split('|')[0] for key in bench['cases']))
        lines += ['', f'## {name[len("bench:"):]}', '',
                  f'`tools/bench/{name[len("bench:"):]}/` in a browser (`tools/bench/measure_frames.py {name}`): each '
                  'case\'s frames\' main-thread work, its mean in milliseconds by how many models it draws (the 95th '
                  'percentile after it), traced by Chrome. The application\'s header states what each case is. On '
                  f'{bench["cpu"]}, {bench["gpu"]}, {bench["display"]}, CPU throttled {bench["throttle"]:g}x, '
                  f'the median of {bench["runs"]} run(s), {bench["commit"]}: another machine\'s are not comparable.', '',
                  '| case | ' + ' | '.join(f'{c} models' for c in counts) + ' |',
                  '|---|' + '---:|' * len(counts)]
        for case in names:
            cells = [bench['cases'].get(f'{case}|{c}') for c in counts]
            lines.append(f'| {case} | ' + ' | '.join(f'{r["mean"]} ({r["p95"]})' if r else '-' for r in cells) + ' |')
    actors = baseline.get('actors', {})
    if actors.get('rows'):
        before = actors.get('before', {})
        old = before.get('rows', {})
        flecs = actors.get('flecs', {}).get('rows', {})
        lines += ['', '## Actors', '',
                  'What an actor costs (`tools/bench/measure_actors.py`, the application `tools/bench/actors/main.c`, whose '
                  'header states what each row and number is): the heap\'s growth an actor, its pools\' slack included, and '
                  'the frames\' own cost an actor a frame (a find\'s rows: a find, or an actor found), the median of '
                  f'{actors.get("runs", 1)} runs, on {actors.get("cpu", "?")}, `{actors.get("variant", "?")}`, '
                  f'{actors.get("commit", "?")}. A check fails a row past its bytes by 5%, or past its time by twice the run\'s own speed against these (the median of its rows\' ratios), and on this machine past 1.5 times its time. '
                  + (f'Before: the same application on the nodes and entities actors replaced, {before.get("commit", "?")} '
                     '(docs/HISTORY.md, "One kind of object, the actor"); a dash where the call didn\'t exist. The store- rows are the ecs\'s store on its own '
                     '(`ecs/bench/wgf_ecs_store_bench.c`), each storage\'s worst case among them.'
                     if before else '')
                  + (' The flecs columns: the same on the store step 3b replaced (docs/HISTORY.md, "flecs or sparse '
                     'sets, measured"), recorded before it went.' if flecs else ''), '',
                  '| row | bytes | ns | flecs: bytes | flecs: ns | before: bytes | before: ns |',
                  '|---|---:|---:|---:|---:|---:|---:|']

        def number(row, key, digits):
            return f'{row[key]:.{digits}f}' if row is not None and key in row else '-'

        for name, row in sorted(actors['rows'].items()):
            was = old.get(name)
            other = flecs.get(name)
            lines.append(f'| {name} | {number(row, "bytes", 1)} | {number(row, "ns", 2)} | '
                         f'{number(other, "bytes", 1)} | {number(other, "ns", 2)} | '
                         f'{number(was, "bytes", 1)} | {number(was, "ns", 2)} |')
    physics2d = baseline.get('physics2d', {})
    if physics2d.get('rows'):
        helix = physics2d.get('references', {}).get('helix-box2d', {})
        sizes = {name: total(lib[name]) for name in ('ecs-platformer', 'physics2d-platformer', 'ecs-arcade3d')
                 if name in lib}
        lines += ['', '## 2D physics', '',
                  'What a 2D mover and a crate cost (`tools/bench/measure_physics2d.py`, the application '
                  '`tools/bench/physics2d/main.c`, whose header states what each row and number is): the frames\' own '
                  'cost, in nanoseconds a mover or a crate a tick, and in milliseconds a tick, the median of '
                  f'{physics2d.get("runs", 1)} runs, on {physics2d.get("cpu", "?")}, `{physics2d.get("variant", "?")}`, '
                  f'{physics2d.get("commit", "?")}. The movers run, turn, and jump on one level of tiles: on the arcade '
                  'body (`wgf_arcade2d.h`), a grid of cells, as physics2d\'s characters (`wgf_body2d.h`), static '
                  'boxes, and on the 3D arcade body (`wgf_arcade3d.h`), the same level as a grid of cubes. A pile is measured from its drop until every crate is asleep (settled: that tick).'
                  + (f' helix-box2d: the same pile on helix-box2d alone, natively through hxcpp '
                     f'(`tools/bench/physics2d/helix/Main.hx`, helix {helix.get("commit", "?")}), Box2D stepped as '
                     'libwgf steps it and its events read. The two worlds aren\'t the same to the bit, so they '
                     'settle at different ticks.' if helix else '')
                  + (' Their size, an example on each: ' + ', '.join(f'{n} {kb(v)} KB' for n, v in sizes.items())
                     + ' of gzip (above).' if sizes else ''), '',
                  '| row | ns | ms a tick | settled | helix-box2d: ns | helix-box2d: ms | helix-box2d: settled |',
                  '|---|---:|---:|---:|---:|---:|---:|']
        for name, row in physics2d['rows'].items():
            ref = helix.get('rows', {}).get(name)
            lines.append(f'| {name} | {row["ns"]:.2f} | {row["ms"]:.4f} | '
                         + (f'{int(row["settled"])}' if 'settled' in row else '-') + ' | '
                         + (f'{ref["ns"]:.2f} | {ref["ms"]:.4f} | {int(ref["settled"])}' if ref else '- | - | -') + ' |')
    for title, applications in (('libwgf', lib), ('libwgt', wgt), ('wgrender-c', wgr)):
        if not applications:
            continue
        lines += ['', f'## Every {title} application', '', '| application | wasm | js | wasm.gz | js.gz | wasm.br | js.br | total.gz | total.br |',
                  '|---|---:|---:|---:|---:|---:|---:|---:|---:|']
        for name, s in sorted(applications.items(), key=lambda kv: total(kv[1]) or 0):
            lines.append(f'| {name} | {kb(s["wasm"]["raw"])} | {kb(s["js"]["raw"])} | {kb(s["wasm"]["gz"])} | '
                         f'{kb(s["js"]["gz"])} | {kb(s["wasm"]["br"])} | {kb(s["js"]["br"])} | {kb(total(s))} | '
                         f'{kb(total(s, "br"))} |')
    return '\n'.join(lines) + '\n'


def emscripten_version():
    return (ROOT / 'cmake' / 'emscripten-version.txt').read_text().split()[0]


def check(measured, baseline):
    """The applications grown past the tolerance, and those that shrank."""
    worse, better = [], []
    for name, sizes in measured.items():
        old = baseline['libwgf']['applications'].get(name)
        if old is None:
            better.append(f'{name}: new ({kb(total(sizes))} KB): --write it into the baseline')
            continue
        new_total, old_total = total(sizes), total(old)
        allowed = old_total + max(old_total * TOLERANCE[0], TOLERANCE[1])
        if new_total > allowed:
            worse.append(f'{name}: {kb(new_total)} KB gzip, was {kb(old_total)} (allowed {kb(allowed)})')
        elif new_total < old_total - max(old_total * TOLERANCE[0], TOLERANCE[1]):
            better.append(f'{name}: {kb(new_total)} KB, was {kb(old_total)}: --write a new baseline')
    return worse, better


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--references', action='store_true', help="build and measure libwgt's and wgrender-c's too")
    ap.add_argument('--write', action='store_true', help='write docs/benchmarks.json and docs/benchmarks.md')
    ap.add_argument('--accept', metavar='REASON', help='with --write: accept growth past the limit, and why')
    ap.add_argument('--check', action='store_true', help='fail on an application grown past the baseline')
    ap.add_argument('--render', action='store_true', help='write docs/benchmarks.md from the baseline alone')
    ap.add_argument('--only', help='comma-separated applications (game:<name> for a game)')
    ap.add_argument('--shard', metavar='K/N', help='the K-th of N shares of the applications, for parallel checks')
    args = ap.parse_args()
    if args.render:
        TABLE.write_text(markdown(json.loads(BASELINE.read_text())))
        print(f'measure_sizes: wrote {TABLE.relative_to(ROOT)} from {BASELINE.relative_to(ROOT)}')
        return 0
    if args.shard and (args.only or args.write):
        ap.error('--shard measures a share for --check; not with --only or --write')
    only = set(args.only.split(',')) if args.only else shard(args.shard) if args.shard else None
    try:
        webhost.emcc()
    except RuntimeError as e:
        print(f'measure_sizes: SKIPPING ({e})')
        return 77 if args.check else 0
    try:
        measured = libwgf_examples(only)
        measured.update(libwgf_games(only))
        measured.update(libwgf_js_examples(only))
        refs = references() if args.references else None
    except RuntimeError as e:
        print(f'measure_sizes: {e}', file=sys.stderr)
        return 1
    baseline = json.loads(BASELINE.read_text()) if BASELINE.exists() else {'libwgf': {'applications': {}}}
    for name in sorted(measured, key=lambda n: total(measured[n])):
        s = measured[name]
        print(f'{name:<20} wasm {kb(s["wasm"]["gz"]):>8} js {kb(s["js"]["gz"]):>7} total {kb(total(s)):>8} KB gz')
    status = 0
    if args.check:
        worse, better = check(measured, baseline)
        for line in better:
            print(f'measure_sizes: {line}')
        for line in worse:
            print(f'measure_sizes: FAIL {line}')
        status = 1 if worse else 0
        print(f'measure_sizes: {"FAIL" if worse else "PASS"}: {len(measured)} application(s) against the baseline')
    if args.write:
        worse, _ = check(measured, baseline)
        if worse and not args.accept:
            for line in worse:
                print(f'measure_sizes: FAIL {line}')
            print('measure_sizes: the baseline is as it was: growth past the limit is reduced, or accepted with '
                  '--accept REASON')
            return 1
        accepted = baseline['libwgf'].get('accepted', [])
        if worse:
            accepted = accepted + [{'commit': commit(ROOT), 'reason': args.accept, 'grown': worse}]
        applications = dict(baseline['libwgf']['applications']) if only else {}
        applications.update(measured)
        budgets = {}
        for game in (ROOT / 'games').glob('*/wgf.json'):
            info = json.loads(game.read_text())
            if info.get('web_budget_kb'):
                budgets[f'game:{info["name"]}'] = info['web_budget_kb']
        baseline['libwgf'] = {'commit': commit(ROOT), 'applications': applications, 'budgets': budgets,
                              'accepted': accepted}
        baseline['emscripten'] = emscripten_version()
        if refs is not None:
            baseline['references'] = refs
        BASELINE.write_text(json.dumps(baseline, indent=1, sort_keys=True) + '\n')
        TABLE.write_text(markdown(baseline))
        print(f'measure_sizes: wrote {BASELINE.relative_to(ROOT)} and {TABLE.relative_to(ROOT)}')
    return status


if __name__ == '__main__':
    sys.exit(main())
