#!/usr/bin/env python3
"""Link a web host trimmed to the calls an application makes, and the JS binding trimmed to the same
calls, for an application compiled to JS from another language: what libwgf's own export does for a
JS game (`wgf export`), from libwgf's staged tree alone.

    python3 $WGF_HOME/tools/trim_host.py --exports calls.json --out DIR [--variant release]

calls.json is {"exports": ["wgf_actor_create", ...]}: the C names of the calls the application
makes (a leading _ is allowed), as hosts/web/exports.json lists them; a binding finds them in
its application. It may also contain "constants": ["WGF_KEY_UP", ...], the enums the application reads
from wgf.js; without it, the trimmed wgf.js retains every enum.

DIR receives wgf-host.js and wgf-host.wasm, linked from lib/wasm32/<variant>/libwgf.a with only
those calls and what the binding always requires (malloc and free, the run's calls, the host
calls the retained calls' binding makes), and wgf.js, trimmed to the same calls, minified in a
release. A release host is linked as libwgf's own release exports are (-O2, Closure,
link-time optimization). The typed layer isn't written.

It runs where it is staged, $WGF_HOME/tools/, and reads the tree around it: lib/, js/, and
the pinned Emscripten in cmake/emscripten-version.txt, which it requires (found through $EMSDK,
else emcc on PATH): a release archive is LLVM bitcode, which only that version links.

Exit codes: 0 written; 3 no Emscripten here, or not the pinned one, or no node beside it (an
application then ships the full host, lib/wasm32/<variant>/, and js/wgf.js whole); 1 anything
else (a call that isn't libwgf's, a failed link), reported on stderr; 2 a usage error. Standard
library only, and it doesn't require a libwgf checkout.
"""
import argparse
import json
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))  # an embedded Python (Windows) doesn't add it
import hostlink  # noqa: E402
import jsbinding  # noqa: E402

HOME = HERE.parent  # the staged tree this is in, $WGF_HOME
NO_EMSCRIPTEN = 3


def say(text):
    print(f'trim_host: {text}', file=sys.stderr, flush=True)


def calls_in(whole):
    """Every call wgf.js has, by its `// wgf: call <name>` line."""
    calls = set()
    for line in whole.splitlines():
        if line.startswith(jsbinding.SECTION):
            what = line[len(jsbinding.SECTION):].split()
            if len(what) == 2 and what[0] == 'call':
                calls.add(what[1])
    return calls


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--exports', required=True, type=Path, help='the calls the application makes (calls.json)')
    parser.add_argument('--out', required=True, type=Path, help='where to write the host and wgf.js')
    parser.add_argument('--variant', choices=('release', 'debug'), default='release',
                        help='the web variant to link from (default: release)')
    args = parser.parse_args()

    archive = HOME / 'lib' / 'wasm32' / args.variant / 'libwgf.a'
    binding = HOME / 'js' / 'wgf.js'
    pin = HOME / 'cmake' / 'emscripten-version.txt'
    if not archive.is_file() or not binding.is_file() or not pin.is_file():
        say(f'no staged libwgf around this tool ({HOME}): it runs from $WGF_HOME/tools/, and requires '
            f'lib/wasm32/{args.variant}/libwgf.a, js/wgf.js, and cmake/emscripten-version.txt')
        return 1
    try:
        wanted = json.loads(args.exports.read_text(encoding='utf-8'))
        names = wanted['exports']
        constants = wanted.get('constants')
        if not isinstance(names, list) or not all(isinstance(n, str) for n in names):
            raise ValueError('"exports" is not a list of names')
        if constants is not None and (not isinstance(constants, list) or not all(isinstance(c, str) for c in constants)):
            raise ValueError('"constants" is not a list of names')
    except (OSError, ValueError, KeyError) as e:
        say(f'{args.exports}: {e}')
        return 1

    whole = binding.read_text(encoding='utf-8')
    # the run's are written by hand, without a `// wgf: call` line
    known = calls_in(whole) | {c.lstrip('_') for c in jsbinding.RUN_CALLS + jsbinding.NAMED_RUN_CALLS}
    unknown = sorted({n.lstrip('_') for n in names} - known)
    if unknown:
        say(f'not libwgf\'s calls (or not this version\'s): {", ".join(unknown)}')
        return 1

    pinned = pin.read_text(encoding='utf-8').split()[0]
    try:
        found = hostlink.emscripten_version()
    except (RuntimeError, OSError) as e:
        say(f'no Emscripten ({e})')
        return NO_EMSCRIPTEN
    if found != pinned:
        say(f'no Emscripten {pinned}, the version this libwgf is built with (found {found}): '
            'emsdk install and activate it')
        return NO_EMSCRIPTEN

    listed, exports = hostlink.host_exports(whole, ['_' + n.lstrip('_') for n in names], trimmed=True)
    release = args.variant == 'release'
    try:
        with tempfile.TemporaryDirectory(prefix='trim_host.') as work:
            hostlink.link(archive, exports, args.out, work, release=release, headless=False)
        trimmed = args.out / 'wgf.js'
        trimmed.write_text(jsbinding.trim(whole, listed, set(constants) if constants is not None else True),
                           encoding='utf-8', newline='\n')
        if release:
            hostlink.minify([trimmed])
    except RuntimeError as e:
        if 'needs node' in str(e):
            say(str(e))
            return NO_EMSCRIPTEN
        say(str(e))
        return 1
    calls = len([e for e in exports if e.lstrip('_').startswith('wgf_')])
    print(f'trim_host: {calls} calls in the host ({args.variant}); wrote wgf-host.js, wgf-host.wasm, and wgf.js '
          f'in {args.out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
