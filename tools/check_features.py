#!/usr/bin/env python3
"""Run the feature test on every target this machine has, and fail when a public call
isn't reached by it.

    tools/check_features.py [--only STEP[,STEP...]] [--browser PATH]

The feature test is one program reaching the whole public API, every component in a scene
among it, in two languages while Haxe is still libwgf's: in JS (bindings/js/tests/feature-test/),
its host wrapped so every call into it is counted (reach.js), and in Haxe
(examples/haxe/feature-test/), built with -D wgf_reach so each of the binding's C calls counts
itself (wgf.impl.Reach). Either fails naming each call it never made. The steps:
  js-node     the JS test under node, on the headless web host, the examples' assets copied
              into its storage
  js-browser  the JS test on the full web host in its page (index.html), in a headless
              Chromium-based browser, the examples' assets served beside it
  hxcpp       built by hxcpp against this machine's staged headless variant, run from a
              bin/ directory with the examples' assets beside it
  node        built for the JS target, run under node on the headless web host, the
              assets copied into its storage
  browser     on the full web host in its page, in a headless Chromium-based browser,
              the assets served beside it
A step that can't run here says `check_features: SKIPPING <step> (<why>)`, and the last
line repeats every skip. Exits 0 when every step that ran passed. Standard library only.
"""
import argparse
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import binding as places  # noqa: E402
import browser  # noqa: E402
import server  # noqa: E402
import variants  # noqa: E402
import webhost  # noqa: E402

ROOT = places.ROOT
PROGRAM = ROOT / 'examples' / 'haxe' / 'feature-test'
JS_TEST = ROOT / 'bindings' / 'js' / 'tests' / 'feature-test'
STEPS = ('js-node', 'js-browser', 'hxcpp', 'node', 'browser')
VERDICT = 'feature test: '
DEFINES = ['wgf_reach']


def report(target, passed, output):
    result, fails = places.verdict(output, VERDICT)
    for line in fails:
        print(line)
    if result is None:
        print('\n'.join(output.strip().splitlines()[-30:]))
    print(f'check_features: {target}: {result or "no verdict"}')
    return passed


def js_site(out, variant):
    """The JS feature test in `out`: its modules and page beside a web host of `variant` and
    the JS binding."""
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    webhost.build(variant, out=out)
    for path in sorted(JS_TEST.glob('*.js')) + [JS_TEST / 'index.html']:
        shutil.copyfile(path, out / path.name)
    return out


def step_js(name, browser_option):
    """The JS feature test, under node or in a browser."""
    try:
        webhost.emcc()
    except RuntimeError as e:
        return str(e)
    if name == 'js-node':
        node = shutil.which('node')
        if node is None:
            return 'no node on PATH'
        variant = variants.web(headless=True)
        site = js_site(places.work_dir('feature-test-js-node'), variant)
        done = subprocess.run([node, str(site / 'node.js'), str(site / 'wgf-host.js'), str(places.ASSETS)], cwd=site,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace',
                              timeout=300)
        result, _ = places.verdict(done.stdout, VERDICT)
        return report(f'js-node ({variant})', done.returncode == 0 and result == 'PASS', done.stdout)
    try:
        browser_path = browser.find_browser(browser_option)
    except RuntimeError as e:
        return str(e)
    variant = variants.web()
    site = places.work_dir('feature-test-js-browser') / 'site'
    js_site(site / 'feature-test', variant)
    base, httpd = server.serve(site)
    try:
        lines = browser.console_until(f'{base}/feature-test/index.html', VERDICT, browser_path, 180, 'feature-test-js')
    finally:
        httpd.shutdown()
    output = '\n'.join(lines)
    result, _ = places.verdict(output, VERDICT)
    return report(f'js-browser ({variant})', result == 'PASS', output)


def step(name, browser_option):
    if name.startswith('js-'):
        return step_js(name, browser_option)
    if places.haxe() is None:
        return 'no haxe on PATH'
    if name == 'hxcpp':
        if not places.has_hxcpp():
            return f'no hxcpp: {places.hxcpp.ensure()}'
        passed, output = places.run_hxcpp('feature-test', PROGRAM, VERDICT, DEFINES, assets=True)
        return report(f'hxcpp ({variants.native("debug-headless")})', passed, output)
    try:
        webhost.emcc()
    except RuntimeError as e:
        return str(e)
    if name == 'node':
        if shutil.which('node') is None:
            return 'no node on PATH'
        passed, output = places.run_node('feature-test', PROGRAM, VERDICT, DEFINES, assets=True)
        return report(f'node ({variants.web(headless=True)})', passed, output)
    try:
        browser_path = browser.find_browser(browser_option)
    except RuntimeError as e:
        return str(e)
    passed, output = places.run_browser('feature-test', PROGRAM, VERDICT, browser_path, DEFINES)
    return report(f'browser ({variants.web()})', passed, output)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--only', help='comma-separated steps: ' + ', '.join(STEPS))
    ap.add_argument('--browser', help='the Chromium-based browser to use')
    args = ap.parse_args()
    chosen = args.only.split(',') if args.only else list(STEPS)
    for name in chosen:
        if name not in STEPS:
            print(f'check_features: no step "{name}" ({", ".join(STEPS)})', file=sys.stderr)
            return 2
    skipped, failed = [], []
    for name in chosen:
        print(f'== {name}', flush=True)
        try:
            outcome = step(name, args.browser)
        except RuntimeError as e:
            print(f'check_features: {e}')
            outcome = False
        if isinstance(outcome, str):
            print(f'check_features: SKIPPING {name} ({outcome})', flush=True)
            skipped.append(f'{name} ({outcome})')
        elif not outcome:
            failed.append(name)
    note = f'; skipped: {", ".join(skipped)}' if skipped else ''
    if failed:
        print(f'check_features: FAIL ({", ".join(failed)}){note}')
        return 1
    print(f'check_features: PASS{note}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
