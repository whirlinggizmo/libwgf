"""Linking libwgf's web host: libwgf for the web without a main, exporting its calls, as
tools/build_host.py and tools/stage_variant.py build it, with the JS binding (wgf.js) every
JS application reaches it through beside it. Standard library only."""
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import examples  # noqa: E402
import hostlink  # noqa: E402
import jsbinding  # noqa: E402
import variants  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
FULL = ROOT / 'hosts' / 'web' / 'exports.json'

# Linking a host and minifying JS are hostlink's, which the staged trim step shares
# (tools/trim_host.py); these are its, for the tools that call them here.
emcc = hostlink.emcc
minify = hostlink.minify
RUNTIME = jsbinding.RUNTIME


def build(variant, exports_file=None, out=None, stage=True, constants=True, typed_used=None, behaviors=False):
    """Link the host, the JS binding beside it (bindings/js/wgf.js: whole for the full
    host, else trimmed to the same calls, with its enums when `constants`), and the typed
    layer (wgf-typed.js: whole, or trimmed to the members `typed_used` names); the
    directory they are in. A trimmed binding retains the Behavior class with `behaviors`."""
    if not variants.is_web(variant):
        raise RuntimeError(f'{variant} is not a web variant')
    if stage:
        examples.prepare(variant)
    staged = variants.lib(variant)
    archive = staged / 'libwgf.a'
    if not archive.exists():
        raise RuntimeError(f'no staged libwgf in {staged}: run tools/stage_variant.py {variant}')
    whole = (jsbinding.BINDING / 'wgf.js').read_text(encoding='utf-8')
    listed = json.loads(Path(exports_file or FULL).read_text(encoding='utf-8'))['exports']
    listed, exports = hostlink.host_exports(whole, listed, trimmed=exports_file is not None)
    out = Path(out) if out else Path(variants.work(variant)) / 'host-out'
    release = variants.cache_variable(variant, 'CMAKE_BUILD_TYPE') == 'Release'
    hostlink.link(archive, exports, out, Path(variants.work(variant)) / 'host', release=release,
                  headless=variants.is_headless(variant))
    binding = whole if exports_file is None else jsbinding.trim(whole, listed, constants, behaviors)
    (out / 'wgf.js').write_text(binding, encoding='utf-8', newline='\n')
    typed = (jsbinding.BINDING / f'{jsbinding.TYPED}.js').read_text(encoding='utf-8')
    if exports_file is not None:  # the typed layer beside it, cut to the members an application names, or none
        typed = jsbinding.trim_typed(typed, typed_used or set())
    (out / f'{jsbinding.TYPED}.js').write_text(typed, encoding='utf-8', newline='\n')
    return out


# What an application runs on, as a web variant stages it (tools/stage_variant.py): the full host, in
# its lib/wasm32/<variant>/, and the whole binding, in js/; the declarations beside the binding
# aren't copied into a site.
HOST_FILES = ('wgf-host.js', 'wgf-host.wasm')
BINDING_FILES = ('wgf.js', f'{jsbinding.TYPED}.js')
RUNS_ON = HOST_FILES + BINDING_FILES


def full(variant, out, stage=True):
    """The full host and the whole JS binding, as the web variant stages them, staged first
    with `stage`, copied into `out`. The directory."""
    if not variants.is_web(variant):
        raise RuntimeError(f'{variant} is not a web variant')
    if stage:
        examples.prepare(variant)
    host, js = variants.lib(variant), variants.home() / 'js'
    if not (host / 'wgf-host.wasm').exists():
        raise RuntimeError(f'no web host staged in {host}: run tools/stage_variant.py {variant}')
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    for name in HOST_FILES:
        shutil.copyfile(host / name, out / name)
    for name in BINDING_FILES:
        shutil.copyfile(js / name, out / name)
    return out


JS_EXAMPLES = ROOT / 'examples' / 'js'


def js_example_config(example):
    """A JS example's example.json, if it has one: its assets and its autopilot, each a
    path from the root (default: none of either)."""
    path = Path(example) / 'example.json'
    config = json.loads(path.read_text(encoding='utf-8')) if path.exists() else {}
    assets = ROOT / config['assets'] if 'assets' in config else None
    autopilot = ROOT / config['autopilot'] if 'autopilot' in config else None
    return assets, autopilot


def build_js_example(example, variant, out, trimmed=False):
    """A JS example (examples/js/<name>/) as a site in `out`: its page and modules, the
    host and the JS binding beside them (with `trimmed`, both cut to the calls and enums
    its modules name, and every JS file minified, as a release export is, and the autopilot's runner, since a
    check flies it), and its assets copied in, when its example.json names any. The directory."""
    example, out = Path(example), Path(out)
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    modules = sorted(example.glob('*.js'))
    for file in [*modules, example / 'index.html']:
        shutil.copyfile(file, out / file.name)
    listing = None
    if trimmed:
        text = ''.join(m.read_text(encoding='utf-8') for m in modules)
        calls, constants = jsbinding.names_in(text)
        typed_used, typed_calls = jsbinding.typed_names_in(
            text, (jsbinding.BINDING / f'{jsbinding.TYPED}.js').read_text(encoding='utf-8'))
        calls |= typed_calls
        behaviors = bool(jsbinding.behavior_calls(text))
        calls |= jsbinding.behavior_calls(text)
        known = set(json.loads(FULL.read_text(encoding='utf-8'))['exports'])
        calls.add('wgf_app_enable_autopilot')  # a check flies it: its host retains the autopilot's runner
        listing = Path(variants.work(variant)) / 'host' / f'{example.name}-exports.json'
        listing.parent.mkdir(parents=True, exist_ok=True)
        listing.write_text(json.dumps({'exports': sorted({'_' + c for c in calls} & known)}, indent=1) + '\n',
                           encoding='utf-8')
        build(variant, listing, out, constants=constants, typed_used=typed_used, behaviors=behaviors)
        minify([out / m.name for m in modules] + [out / 'wgf.js', out / f'{jsbinding.TYPED}.js'])
    else:
        full(variant, out)
    assets, _ = js_example_config(example)
    if assets is not None:
        shutil.copytree(assets, out / 'assets')
    return out


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there isn\'t anything to run.').parse_args()
    raise SystemExit('webhost.py: a module the other tools import: there isn\'t anything to run')
