#!/usr/bin/env python3
"""Run the feature test on every target this machine has, and fail when a public call
isn't reached by it.

    tools/check_features.py [--only STEP[,STEP...]] [--browser PATH]

The feature test (bindings/js/tests/feature-test/) is one test reaching the whole public
API, every component in a scene file among it, its host wrapped so every call into it is counted
(reach.js). It fails naming each call it never made. The steps:
  node        under node, on the headless web host, the examples' assets copied into its
              storage
  browser     on the full web host in its page (index.html), in a headless Chromium-based
              browser, the examples' assets served beside it
  trimmed     under node as `node`, its typed layer and raw binding trimmed to what its
              modules name, as a release export trims them: a member or a call the trimming
              lost fails it
Where this machine's debug-headless build has the echo server (libwgf/net/echo/wgf_net_echo.c),
each step starts it: its WebSocket under node and in the browser, its WebTransport in the browser,
with a certificate openssl makes for 10 days (a browser pins one by its hash only so). Without it,
or without openssl or MsQuic, the step notes what it didn't test.
A step that can't run here prints `check_features: SKIPPING <step> (<why>)`, and the last
line repeats every skip. Exits 0 when every step that ran passed. Standard library only.
"""
import argparse
import base64
import hashlib
import json
import os
import shutil
import subprocess
import sys
import urllib.parse
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import browser  # noqa: E402
import jsbinding  # noqa: E402
import msquic  # noqa: E402
import server  # noqa: E402
import variants  # noqa: E402
import webhost  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
JS_TEST = ROOT / 'bindings' / 'js' / 'tests' / 'feature-test'
ASSETS = ROOT / 'examples' / 'assets'
STEPS = ('node', 'browser', 'trimmed')
VERDICT = 'feature test: '
NOTE = 'feature test: NOTE '  # what the machine did that isn't libwgf's, printed pass or fail


def verdict(output, mark):
    """The test's last `mark` line's verdict (PASS, FAIL ...), and its lines of failure."""
    lines = output.splitlines()
    found = [line for line in lines if mark in line]
    fails = [line for line in lines if 'FAIL' in line or '[ERROR]' in line or 'ERROR exception' in line]
    return (found[-1].split(mark, 1)[1].strip() if found else None), fails


def work_dir(name):
    """A run's scratch, under the headless web variant's build: build/<preset>/features/<name>."""
    path = Path(variants.work(variants.web(headless=True))) / 'features' / name
    path.mkdir(parents=True, exist_ok=True)
    return path


def report(target, passed, output):
    result, fails = verdict(output, VERDICT)
    for line in fails + [line for line in output.splitlines() if NOTE in line]:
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
    webhost.full(variant, out)
    for path in sorted(JS_TEST.glob('*.js')) + [JS_TEST / 'index.html']:
        shutil.copyfile(path, out / path.name)
    return out


def trim_site(site):
    """The binding beside the test in `site` trimmed to what its modules name, as a release export
    is (tools/webhost.py's build_js_example): wgf-typed.js to the members, wgf.js to the calls."""
    text = ''.join(path.read_text(encoding='utf-8') for path in sorted(JS_TEST.glob('*.js')))
    calls, constants = jsbinding.names_in(text)
    used, typed_calls = jsbinding.typed_names_in(text, (site / f'{jsbinding.TYPED}.js').read_text(encoding='utf-8'))
    behaviors = jsbinding.behavior_calls(text)
    whole = (site / 'wgf.js').read_text(encoding='utf-8')
    (site / 'wgf.js').write_text(jsbinding.trim(whole, calls | typed_calls | behaviors, constants, bool(behaviors)),
                                 encoding='utf-8')
    typed = (site / f'{jsbinding.TYPED}.js').read_text(encoding='utf-8')
    (site / f'{jsbinding.TYPED}.js').write_text(jsbinding.trim_typed(typed, used), encoding='utf-8')


def echo_server(work, webtransport):
    """The echo server started (libwgf/net/echo/wgf_net_echo.c, this machine's debug-headless build's), with
    a certificate of 10 days where `webtransport` and openssl is here: (its process, its addresses: ws, and wt
    and hash where its WebTransport started), or (None, why)."""
    name = 'wgf-echo.exe' if os.name == 'nt' else 'wgf-echo'
    program = variants.work(variants.native('debug-headless')) / 'libwgf' / 'net' / name
    if not program.exists():
        return None, f'no echo server: {program} isn\'t built'
    command, hash_hex = [str(program), '--stdin'], None
    if webtransport and shutil.which('openssl'):
        work.mkdir(parents=True, exist_ok=True)
        cert, key = work / 'echo_cert.pem', work / 'echo_key.pem'
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:prime256v1',
                        '-nodes', '-keyout', str(key), '-out', str(cert), '-days', '10', '-subj', '/CN=localhost'],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        pem = cert.read_text(encoding='ascii')
        der = base64.b64decode(''.join(line for line in pem.splitlines() if line and not line.startswith('-----')))
        hash_hex = hashlib.sha256(der).hexdigest()
        command += ['--cert', str(cert), '--key', str(key)]
    env = dict(os.environ)  # the pinned MsQuic, from the cache, where the system doesn't have one
    library = msquic.cached('windows-x64-openssl' if os.name == 'nt' else 'linux-x64')
    if library is not None:
        name = 'PATH' if os.name == 'nt' else 'LD_LIBRARY_PATH'
        env[name] = str(library.parent) + os.pathsep + env.get(name, '')
    process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=env)
    line = process.stdout.readline().split()
    if len(line) != 3 or line[0] != 'wgf-echo:':
        process.kill()
        return None, 'the echo server didn\'t start'
    addresses = {'ws': line[1]}
    if line[2] != 'none' and hash_hex:
        addresses.update({'wt': line[2], 'hash': hash_hex})
    return process, addresses


def echo_note(addresses):
    """What a step's run of the echo server tests, as a line of its own."""
    if isinstance(addresses, str):
        print(f'check_features: NOTE {addresses}', flush=True)
    elif 'wt' not in addresses:
        print('check_features: NOTE the echo server without WebTransport (no MsQuic, openssl, or libwtf)', flush=True)


def step(name, browser_option):
    """The JS feature test, under node (whole or trimmed) or in a browser."""
    try:
        webhost.emcc()
    except RuntimeError as e:
        return str(e)
    if name in ('node', 'trimmed'):
        node = shutil.which('node')
        if node is None:
            return 'no node on PATH'
        variant = variants.web(headless=True)
        site = js_site(work_dir(name), variant)
        if name == 'trimmed':
            trim_site(site)
        process, addresses = echo_server(work_dir(name + '-echo'), False)
        if isinstance(addresses, str):
            echo_note(addresses)
        environment = dict(os.environ, WGF_FEATURE_ECHO=json.dumps({'ws': addresses['ws']} if process else {}))
        try:
            done = subprocess.run([node, str(site / 'node.js'), str(site / 'wgf-host.js'), str(ASSETS)], cwd=site,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace',
                                  timeout=300, env=environment)
        finally:
            if process:
                process.kill()
        result, _ = verdict(done.stdout, VERDICT)
        return report(f'{name} ({variant})', done.returncode == 0 and result == 'PASS', done.stdout)
    try:
        browser_path = browser.find_browser(browser_option)
    except RuntimeError as e:
        return str(e)
    variant = variants.web()
    site = work_dir('browser') / 'site'
    js_site(site / 'feature-test', variant)
    process, addresses = echo_server(work_dir('browser-echo'), True)
    echo_note(addresses)
    query = '?' + urllib.parse.urlencode(addresses) if process else ''
    base, httpd = server.serve(site)
    try:
        lines = browser.console_until(f'{base}/feature-test/index.html{query}', VERDICT, browser_path, 180,
                                      'feature-test-js')
    finally:
        httpd.shutdown()
        if process:
            process.kill()
    output = '\n'.join(lines)
    result, _ = verdict(output, VERDICT)
    return report(f'browser ({variant})', result == 'PASS', output)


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
